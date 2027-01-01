// Goose compiler — the typechecker's calls (definitions of TypeCheck members,
// typecheck.h): overload resolution with generic inference (§7.1, §7.7),
// case-function dispatch (§8.2), specialization in call-graph order (§10.1,
// §10.2) with the recursion rules (§7.8) and return roots (§9.2), extern
// declarations (§7.10), thread entry points (§11.2), and function values
// (§7.6).
#pragma once

namespace goose {

// A `deprecated` function (§7.15). The warning names it, and repeats the
// declaration's string when it has one: `copy_into is deprecated: use copy_from`.
inline void WarnDeprecatedFn(TypeCheck &tc, Node *at, SFunction *sf) {
    if (!sf || !sf->isdeprecated) return;
    if (at && tc.ast.FetchedOrBuiltinFile(at->line.fileidx)) return;
    auto msg = cat(sf->name, " is deprecated");
    if (!sf->deprecatemsg.empty()) Append(msg, ": ", sf->deprecatemsg);
    tc.Warn(at, msg);
}

// A direct call, `f(...)` or `a.f(...)`, of one. A call through a function
// value warns where that value is named (WarnDeprecatedValue), not here:
// the callee's name is the variable's, not the function's.
inline void WarnDeprecatedCall(TypeCheck &tc, Call *c, string_view name, SFunction *sf) {
    if (!sf || !sf->isdeprecated) return;
    auto direct = false;
    if (auto id = Is<Ident>(c->callee)) direct = id->name == name;
    else if (Is<Dot>(c->callee)) direct = true;
    if (direct) WarnDeprecatedFn(tc, c, sf);
}

// Naming a deprecated function as a value. A set warns only when every
// overload is deprecated, so a live overload of the same name stays quiet
// until a call selects the deprecated one.
inline void WarnDeprecatedValue(TypeCheck &tc, Node *at, const vector<SFunction *> &fns) {
    if (fns.empty()) return;
    for (auto sf : fns)
        if (!sf->isdeprecated) return;
    WarnDeprecatedFn(tc, at, fns[0]);
}


// ------------------------------------------------------------------
// Capability contracts. A function's `uses { Cap, ... }` is a static effect
// contract: a call to it is legal where the caller's own `uses` (or an
// enclosing function's) contains every required capability, or where an
// active `provide { Cap = Impl }` discharges it. No runtime representation is
// emitted.

// The lexical function whose body is being checked: the innermost frame that
// belongs to a named function, else null (global initializer).
inline SFunction *CapabilityCurrentFn(TypeCheck &tc) {
    for (int i = (int)tc.frames.size() - 1; i >= 0; i--) {
        auto sp = tc.frames[(size_t)i].spec;
        if (sp && sp->sf) return sp->sf;
    }
    return nullptr;
}

inline bool CapabilityIsDeclared(TypeCheck &tc, string_view cap) {
    for (auto f = CapabilityCurrentFn(tc); f; f = f->outer)
        for (auto &u : f->caps)
            if (u.name == cap) return true;
    return false;
}

inline string_view CapabilityProvidedImpl(TypeCheck &tc, string_view cap) {
    string_view fallback;
    for (auto f = CapabilityCurrentFn(tc); f; f = f->outer) {
        for (auto &p : f->provides) {
            if (p.cap == cap) return p.impl;
            // A call names the capability's namespace (`Clock::now`), while
            // the declaration may live in another namespace (`X::Clock`).
            if (SplitName(p.cap, string_view()).leaf == cap && fallback.empty())
                fallback = p.impl;
        }
    }
    return fallback;
}

inline void CapabilityCheckCall(TypeCheck &tc, Node *at, SFunction *callee) {
    if (!callee) return;
    for (auto &u : callee->caps) {
        if (u.name.empty() || CapabilityIsDeclared(tc, u.name)) continue;
        if (!CapabilityProvidedImpl(tc, u.name).empty()) continue;
        auto cur = CapabilityCurrentFn(tc);
        tc.Error(at, cat("call to ", callee->qname, " requires capability ", u.name,
                         ", which is not declared in the uses of ",
                         cur ? cur->qname : string_view("the global initializer"),
                         " and not provided here"));
    }
}

// In a `provide { Cap = Impl }` scope, a qualified call Cap::op(...) resolves
// statically to Impl::op(...) when that namespace declares it. This is plain
// compile-time name resolution: no dispatch, no runtime table.
inline void CapabilityRedirectProvidedCall(TypeCheck &tc, Call *c, Ident *id,
                                      vector<SFunction *> &cands) {
    auto ref = SplitName(id->name, id->ns);
    if (!ref.qualified || ref.ns.empty()) return;
    auto impl = CapabilityProvidedImpl(tc, ref.ns);
    if (impl.empty()) return;
    auto q = tc.ast.Intern(cat(impl, "::", ref.leaf));
    const auto &repl = tc.ast.LookupFunctions(q, string_view());
    if (repl.empty())
        tc.Error(c, cat("provide: implementation namespace ", impl,
                        " has no function ", ref.leaf, " for capability operation ",
                        id->name));
    cands.assign(repl.begin(), repl.end());
}

// ------------------------------------------------------------------
// Calls: builtin members, builtins, UFCS, overload resolution with
// generic inference (§7.1, §7.7), and case-function tag dispatch (§8.2).

inline Val TypeCheck::CheckCall(Call *c, TypeExpr *expected) {
    // A node may be re-checked in argument phase 2; reset annotations.
    c->spec = nullptr;
    c->dispatch.clear();
    c->builtin = -1;
    c->rettypes.clear();
    c->fmtspecs.clear();
    c->fmtcontexts.clear();
    contextualfloats.erase(c);
    phase2waits.erase(c);
    lastcallrets.clear();
    c->args.erase(c->args.begin() + c->firstdefault,
                  c->args.begin() + c->firstdefault + c->ndefaults);
    c->firstdefault = c->ndefaults = 0;
    // The types written here name what they name here: the type arguments,
    // unless the checker made the call, and a trailing block's parameter
    // types, whose sizes may name none of its parameters either.
    if (!c->implicit)
        for (auto t : c->tyargs) ConstNamesIn(t);
    if (auto fv = c->trailing) {
        for (auto &p : fv->params)
            if (p.type) ConstNamesIn(p.type);
        SignatureNames(fv->params, {}, {});
    }
    // Arguments construct into parameter slots, not whatever destination
    // encloses this call, and a parameter's constness is its instantiation's
    // (§9.5); member ops re-set both for element pushes.
    Saved<vector<Dest>> results(callresultdsts, c == multidestnode ? multidests
                                                                 : vector<Dest> { curdst });
    Saved<TypeExpr *> resulttype(callresulttype, expected);
    Saved<bool> forward(callforwarding, c == multidestnode);
    DestScope ds(*this, Dest {});
    SlotScope ss(*this, false);
    // A clause is a built-in check even where the program overloads assert.
    if (c->req) return CheckBuiltin(c, *LookupBuiltin("assert"), c->args, nullptr);
    // A coroutine's call, restated by an earlier check of it (CheckCoroCall).
    if (c->lowered) {
        auto lit = Is<StructLit>(Is<VarDecl>(c->lowered->stmts[0])->inits[0]);
        return CheckLoweredCall(c, lit->type->struc->st->coro, expected);
    }
    if (auto d = Is<Dot>(c->callee)) return CheckUfcsCall(c, d, expected);
    if (auto id = Is<Ident>(c->callee)) return CheckNamedCall(c, id, expected);
    Error(c, "this expression cannot be called");
}

inline Val TypeCheck::CheckNamedCall(Call *c, Ident *id, TypeExpr *expected) {
    if (!id->expansionerror.empty()) Error(id, string(id->expansionerror));
    // A variable in scope hides the functions of its name (§11.1). A global
    // one does not: no variable can be called, so the call names the
    // functions the namespaces declare, which a global variable of the same
    // name is declared beside.
    if (auto vd = LookupVar(id->name, id->ns); vd && !vd->isglobal)
        Error(c, cat(id->name, " is a variable, not a function"));
    const FnValBind *fb;
    if (auto t = LookupTypeParam(id->name, fb)) {
        if (t->kind == TY_CONSTARG) Error(c, cat(id->name, " is an integer generic parameter, not a function"));
        Error(c, cat("type parameter ", id->name, " is bound to the type ", TypeStr(t),
                     ", not a function"));
    }
    if (fb) {
        id->vdef = nullptr;
        return CheckFunValCall(c, *fb, expected);
    }
    FnSpec *env = nullptr;
    auto cands = LookupLocalFns(id->name, env);
    if (cands.empty()) {
        DefaultScopeName(id->name, c, false);
        cands = ast.LookupFunctions(id->name, id->ns);
        CapabilityRedirectProvidedCall(*this, c, id, cands);
    }
    // The builtins are global: `::f` reaches one past a namespaced f, and
    // `ns::f` never names one.
    auto bd = LookupBuiltin(GlobalLeaf(id->name));
    if (!cands.empty()) {
        Node *nopre = nullptr;
        // A user function set sharing a builtin's name (a `format`
        // overload, §3.7) takes the calls it matches; the builtin the rest,
        // which checks the arguments from where the call began.
        auto entry = MarkFlow();
        auto nomatch = false;
        auto v = ResolveCall(c, cands, env, id->name, nullptr, nopre, entry,
                             bd ? &nomatch : nullptr, expected);
        if (!nomatch) return v;
        RewindFlow(entry);
        // take and replace are for linear values (§5.5):
        // any other call of a user function of the name is that function's
        // to judge.
        if ((bd->kind == B_TAKE || bd->kind == B_REPLACE) &&
            !(c->args.size() >= 1 && c->args[0]->exprtype && HoldsLinear(c->args[0]->exprtype)))
            return ResolveCall(c, cands, env, id->name, nullptr, nopre, entry, nullptr, expected);
        // Without a cast, an argument might have matched a function (JudgeCastAt).
        auto fallback = builtinfallback;
        fallback.insert(c->args.begin(), c->args.end());
        Saved<unordered_set<Node *>> fs(builtinfallback, std::move(fallback));
        return CheckBuiltin(c, *bd, c->args, nullptr);
    }
    if (!bd) {
        if (LookupVar(id->name, id->ns))
            Error(c, cat(id->name, " is a variable, not a function"));
        Error(c, cat("unknown function: ", id->name));
    }
    if (bd->flags & BF_PROPERTY)
        Error(c, cat(id->name, " is a property (use a.", id->name, "), not a call"));
    return CheckBuiltin(c, *bd, c->args, nullptr);
}

// The nested functions a name reaches from the current point, with the
// lexical environment of the frame that declares them: those of the name
// declared so far in the innermost of this frame's scopes that declares one,
// else those of the innermost scope declaring one that the body sees outside
// them (ForOuterFns). The functions of one name in one scope are an
// overload set (§7.5), in declaration order; empty for none. Of several
// with the same parameter types the one met first wins, as a later local
// shadows an earlier one: the latest declared so far, and in a body the
// latest declared at or before it, then the first after it.
inline vector<SFunction *> TypeCheck::LookupLocalFns(string_view name, FnSpec *&env) {
    vector<OuterFn> found;
    auto add = [&](const OuterFn &o) {
        for (auto &f : found) {
            if (f.sf->params.size() != o.sf->params.size()) continue;
            auto same = true;
            for (size_t i = 0; i < f.sf->params.size() && same; i++) {
                auto a = f.sf->params[i].type, b = o.sf->params[i].type;
                same = a && b ? TypeEq(a, b) : !a && !b;
            }
            if (same) return;
        }
        found.push_back(o);
    };
    auto top = (int)frames.size() - 1;
    auto local = false;
    for (auto i = (int)localfns.size() - 1; i >= 0 && localfns[i].first >= frames[top].scopebase;
         i--) {
        if (localfns[i].second->name != name) continue;
        env = frames[top].lexspec;
        local = true;
        auto si = localfns[i].first;
        for (auto j = i; j >= 0 && localfns[j].first >= si; j--)
            if (localfns[j].first == si && localfns[j].second->name == name)
                add(OuterFn { localfns[j].second, env, 0, j });
        break;
    }
    if (!local) {
        auto serial = 0;
        ForOuterFns(top, [&](const OuterFn &o) {
            if (o.sf->name != name) return false;
            if (found.empty()) {
                serial = o.scopeserial;
                env = o.env;
            } else if (o.scopeserial != serial) {
                return false;
            }
            add(o);
            return false;
        });
    }
    std::sort(found.begin(), found.end(),
              [](const OuterFn &a, const OuterFn &b) { return a.order < b.order; });
    vector<SFunction *> fns;
    for (auto &f : found) fns.push_back(f.sf);
    return fns;
}

// The same as one function value: the set's first member, or the whole set
// where it has several (FnValBind::set), whose storage lasts the check.
inline FnValBind TypeCheck::LocalFnValue(const vector<SFunction *> &fns, FnSpec *env) {
    FnValBind fb;
    fb.named = fns[0];
    fb.env = env;
    if (fns.size() > 1) fb.set = &*fnsets.insert(fns).first;
    return fb;
}

inline Val TypeCheck::CheckUfcsCall(Call *c, Dot *d, TypeExpr *expected) {
    if (d->accessorowner) Error(d, "const for field accessor is not callable");
    auto bd = LookupBuiltin(d->name);
    auto entry = MarkFlow();
    Val ov;
    {
        PathScope ps(*this, d->obj);
        Discovering discovering(*this, c);
        ov = CheckV(d->obj, nullptr, bd && (bd->flags & BF_MEMBER));
    }
    d->obj->exprtype = ov.type;
    auto rt = ov.type;
    auto optional = IsOptional(rt);
    if (rt->kind == TY_REF) rt = rt->ref->sub;
    // Built-in members first (§7.1), then free functions, then the
    // remaining builtins (a.f(b) is exactly f(a, b)). Only a member needs
    // an optional receiver narrowed first: the others take it as f(a, b)
    // takes a, so r.assert() is what narrows r (§3.8).
    if (bd && (bd->flags & BF_MEMBER) && !(bd->flags & BF_PROPERTY) &&
        rt->kind == TY_ARRAY) {
        CheckWaitingArg(c, d->obj, &entry);
        if (optional) Error(c, "optional value must be narrowed (if/guard/assert) before use");
        // A member works on the receiver's value, which for a control
        // construct is a copy of the branch taken.
        if (ov.implicitcopy) ImplicitCopyError(ov.implicitcopy);
        RefCopyWarnings(ov);
        auto argnodes = c->ArgNodes();
        d->member = bd->kind;
        auto v = CheckBuiltin(c, *bd, argnodes, &ov);
        c->SetArgNodes(argnodes);
        return v;
    }
    if (rt->kind == TY_STRUCT) {
        for (auto &f : rt->struc->st->fields)
            if (!f.ispad && f.name == d->name)
                Error(c, cat("field ", d->name, " is not callable"));
    }
    // Past the variables, which a member call passes over, the name resolves
    // as a call's does, with the receiver type's namespace ahead of the
    // call's own (§11.1). A type parameter of the name hides the functions
    // of the name.
    const FnValBind *fb;
    if (auto t = LookupTypeParam(d->name, fb)) {
        if (t->kind == TY_CONSTARG) Error(c, cat(d->name, " is an integer generic parameter, not a function"));
        Error(c, cat("type parameter ", d->name, " is bound to the type ", TypeStr(t),
                     ", not a function"));
    }
    if (fb)
        Error(c, cat("type parameter ", d->name, " is bound to a function value, which is "
                     "called as ", d->name, "(...), not as a member"));
    FnSpec *env = nullptr;
    auto cands = LookupLocalFns(d->name, env);
    if (cands.empty()) {
        DefaultScopeName(d->name, c, true);
        cands = ast.LookupMethods(d->name, d->ns, rt);
    }
    if (!cands.empty())
        return ResolveCall(c, cands, env, d->name, &ov, d->obj, entry, nullptr, expected);
    // A member builtin taking any receiver (bytes_of) takes it as checked;
    // any other checks it as its first argument, from where the call began.
    if (bd && !(bd->flags & BF_MEMBER)) RewindFlow(entry);
    else CheckWaitingArg(c, d->obj, &entry);
    NoArrayJoin(ov);
    if (bd && !(bd->flags & BF_PROPERTY)) {
        RefCopyWarnings(ov);
        auto argnodes = c->ArgNodes();
        auto v = CheckBuiltin(c, *bd, argnodes, &ov);
        c->SetArgNodes(argnodes);
        return v;
    }
    if (bd) Error(c, cat(".", d->name, " is a property, not a call"));
    if (LacksByError(rt)) throw Abandoned {};
    Error(c, cat("unknown function or member: ", d->name));
}

// A non-fixed lvalue argument passes by reference (§4.1): it becomes `&a`
// before any candidate sees it. The user's own `&` on one is redundant,
// except in generic code, where another instantiation may need it, as a
// cast's (§6.3). A control construct's value is no storage, even where its
// one branch is: a reference parameter binds its branches instead
// (BindBranchesByRef).
inline void TypeCheck::RefArg(Node *&a, Val &v) {
    // A resizable without a header of its own (C.2) stays a value, which a
    // slice parameter still takes whole.
    if (IsNonFixedLValue(v) && !v.storagebranches && Referenceable(a, v)) a = AutoRef(a, v);
    else if (UserRefOf(a) && IsNonFixedRef(v) && !InGenericCode())
        Warn(a, cat("redundant &: ", ExprStr(Is<Unary>(a)->child),
                    " is passed by reference without it (§4.1)"));
}

// The type bindings a parameter default sees (§7.1): the function's own, and
// those of the functions a nested one is declared in that no type parameter
// of a function inside hides (§11.1), but no function value bound to a
// generic parameter, which a default does not call.
inline FnSpec *TypeCheck::ParamDefaultEnv(const MatchInfo &mi) {
    auto env = ast.NewFunValEnv();
    env->bindings = mi.bindings;
    vector<string_view> hidden;
    for (auto &g : mi.sf->generics) hidden.push_back(g.name);
    for (auto sp = mi.env; sp; sp = sp->lexparent) {
        for (auto &b : sp->bindings)
            if (find(hidden.begin(), hidden.end(), b.first) == hidden.end())
                env->bindings.push_back(b);
        for (auto &b : sp->bindings) hidden.push_back(b.first);
        for (auto &[n, fb] : sp->fnvals) hidden.push_back(n);
    }
    return env;
}

// Runs f, which checks the default of parameter `param` of the function
// mi resolved c to, in the default's own frame (DefaultScope).
template<typename F>
void TypeCheck::InParamDefault(Call *c, const MatchInfo &mi, FnSpec *env, size_t param, F f) {
    EachDefaultInPlace([&](Frame &fr) {
        if (fr.defaultfn == mi.sf && fr.defaultparam == (int)param)
            Error(c, cat("the default of parameter ", mi.sf->params[param].name, " of ",
                         mi.sf->qname, " leads to this call, which takes it again (§7.1)"));
    });
    DefaultScope ds(*this, env, c->line);
    auto &fr = frames.back();
    fr.defaultfn = mi.sf;
    fr.defaultparam = (int)param;
    if (auto it = declsiteof.find({ mi.env, mi.sf }); mi.sf->isnested && it != declsiteof.end())
        fr.defaultsite = it->second;
    f();
}

// Each parameter the call leaves out takes its default (§7.1): a fresh clone
// of the declaration's expression, among the arguments where the missing one
// would be, checked as they are -- for the specialization's key here, and
// against its parameter in phase 2 -- but in a frame of its own
// (InParamDefault). A default is no argument in overload resolution: it only
// has to fit the type its parameter has there, as an argument would.
inline void TypeCheck::AddParamDefaults(Call *c, MatchInfo &best, vector<Node *> &argnodes,
                                        vector<Val> &argvals, bool receiver, FnSpec *env) {
    auto shift = receiver ? 1 : 0;
    auto P = best.paramtypes.size();
    c->firstdefault = (int)best.nwritten - shift;
    c->ndefaults = (int)(P - best.nwritten);
    Discovering discovering(*this, c);
    for (auto i = best.nwritten; i < P; i++) {
        auto &p = best.sf->params[i];
        auto pt = best.paramtypes[i];
        auto d = p.defaultval->Clone(ast);
        c->args.insert(c->args.begin() + (int)(i - shift), d);
        argnodes.insert(argnodes.begin() + (int)i, d);
        Val v;
        InParamDefault(c, best, env, i, [&]() {
            FlowMark pre;
            auto construct = IsBranchConstruct(d);
            if (construct) pre = MarkFlow();
            {
                PathScope ps(*this, d);
                v = CheckV(argnodes[i], nullptr);
            }
            RefArg(argnodes[i], v);
            argnodes[i]->exprtype = v.type;
            vector<pair<string_view, TypeExpr *>> nobindings;
            auto tier = 0;
            fitfail.clear();
            if (p.type->kind != TY_SLICE) NoArrayJoin(v);
            if (!UnifyArg(pt, v, nobindings, tier))
                Error(d, cat("the default of parameter ", p.name, " cannot be passed as ",
                             TypeStr(pt), ": ",
                             fitfail.empty() ? cat("it is ", TypeStr(v.type)) : fitfail));
            BindBranchByRef(argnodes[i], v, pt, p.type, construct ? &pre : nullptr);
        });
        c->args[i - shift] = argnodes[i];
        argvals.insert(argvals.begin() + (int)i, v);
    }
}

// Phase 1 checks the arguments bottom-up for resolution, from `entry`, where
// the call began (ahead of a receiver, which its caller checked). Phase 2
// checks each again against its concrete parameter type (adapting literals
// etc.), from `entry` once more and in the order they are evaluated, and the
// body is checked after them, as it runs: the flow the call leaves is that
// of phase 2 and the body, and what phase 1 did to it is gone (FlowMark). A
// call whose phase 2 waits (Phase2Waits) has only phase 1 to go on.
inline Val TypeCheck::ResolveCall(Call *c, vector<SFunction *> &cands, FnSpec *env,
                                  string_view name, Val *preval, Node *&prenode,
                                  const FlowMark &entry, bool *nomatch, TypeExpr *expected) {
    auto entryreach = entry.flow.reachable;
    vector<Node *> argnodes;
    vector<Val> argvals;
    ArgMarks premarks;
    argnodes.reserve(c->args.size() + 1);
    argvals.reserve(c->args.size() + 1);
    if (prenode) {
        if (IsBranchConstruct(prenode)) premarks.push_back({ 0, entry });
        auto v = *preval;
        RefArg(prenode, v);
        argnodes.push_back(prenode);
        argvals.push_back(std::move(v));
    }
    {
        Discovering discovering(*this, c);
        for (auto &a : c->args) {
            if (IsBranchConstruct(a)) premarks.push_back({ argnodes.size(), MarkFlow() });
            Val v;
            {
                PathScope ps(*this, a);
                v = CheckV(a, nullptr, nomatch != nullptr);
            }
            // A pending array (`var out = []`) is completed by the builtin
            // sharing this name (push, append, alloc_index, alloc_ref,
            // format), never by user code.
            if (nomatch && IsPendingArray(v.type)) {
                *nomatch = true;
                return Val {};
            }
            RefArg(a, v);
            argnodes.push_back(a);
            a->exprtype = v.type;
            argvals.push_back(std::move(v));
        }
    }
    // A function whose header was lost to a parse error has nothing to
    // check the call against, nor the call's result to go on with.
    for (auto sf : cands)
        if (sf->brokensig) throw Abandoned {};
    MatchInfo best;
    vector<MatchInfo> tied, converting;
    string failures;
    MatchCandidates(c, cands, env, argvals, tied, converting, &failures, name);
    if (!tied.empty()) best = tied[0];
    auto ambiguous = [&](const vector<MatchInfo> &set) {
        // A default is no argument, and ranks as none (§7.1): `f(a, b = 0)`
        // beside `f(a)` makes every `f(x)` ambiguous, which says so.
        string which;
        for (auto &mi : set) {
            Append(which, "\n  candidate ", name, " at ", Where(mi.sf->line));
            for (auto i = mi.nwritten; i < mi.sf->params.size(); i++)
                Append(which, i == mi.nwritten ? ", taking the default of " : ", ",
                       mi.sf->params[i].name);
        }
        Error(c, cat("ambiguous call to ", name, ": multiple overloads match equally well",
                     which));
    };
    if (tied.size() > 1) ambiguous(tied);
    if (tied.empty()) {
        // Tag dispatch (§8.2): the match-as-overload-set form.
        auto v = TryDispatch(c, cands, env, argnodes, argvals, name, entry, premarks);
        if (v.type) return v;
        if (nomatch) {   // The caller has a builtin of this name to fall back on.
            *nomatch = true;
            return Val {};
        }
        // An overload converting an integer argument to a float is the last
        // resort, after dispatch and a builtin: a call either took before
        // the conversion was implicit takes it still (§7.1).
        if (converting.empty()) {
            // What a call would give with an exemplar's opaque argument
            // (CheckExemplars), which only a real binding could resolve.
            for (auto &av : argvals)
                if (HasOpaque(av.type)) {
                    TakeArgsAsChecked(c, argnodes, entry);
                    v = Val {};
                    v.type = OpaqueMember();
                    return v;
                }
            for (auto &av : argvals) NoArrayJoin(av);
            // A parameter of a type naming nothing takes no argument, which
            // is the consequence of the error reported at the name.
            if (!ast.unknowntypes.empty())
                for (auto sf : cands)
                    for (auto &p : sf->params)
                        if (p.type && MentionsUnknown(p.type)) throw Abandoned {};
            Error(c, cat("no matching overload for call to ", name, failures));
        }
        if (converting.size() > 1) ambiguous(converting);
        best = converting[0];
    }
    CapabilityCheckCall(*this, c, best.sf);
    // A coroutine, which a call from another coroutine's body runs to its
    // end: the call is restated as the frame it starts and resumes
    // (CheckCoroCall), and checked from where it began.
    if (best.sf->iscoro) {
        RewindFlow(entry);
        return CheckCoroCall(c, best.sf, argnodes, expected);
    }
    // Without a cast, the call resolves as it does where it comes to best
    // again: as the one match that ranks best, or as the one that converts
    // an integer to a float, where neither tag dispatch (an ADT argument)
    // nor a builtin of the name comes first.
    JudgeCallCasts(cands, best, argnodes, argvals, [&](vector<Val> &trial) {
        vector<MatchInfo> ties, conv;
        MatchCandidates(c, cands, env, trial, ties, conv, nullptr, name);
        if (ties.size() == 1) return SameMatch(ties[0], best);
        auto adt = any_of(trial.begin(), trial.end(), [](const Val &av) {
            auto t = IsPlainRef(av.type) ? av.type->ref->sub : av.type;
            return t && t->kind == TY_ENUM;
        });
        return ties.empty() && conv.size() == 1 && !nomatch && !adt && SameMatch(conv[0], best);
    });
    ContextualFloatCall(c, cands, env, argnodes, argvals, best, expected, name);
    FnSpec *denv = nullptr;
    if (best.nwritten < best.paramtypes.size()) {
        denv = ParamDefaultEnv(best);
        AddParamDefaults(c, best, argnodes, argvals, prenode != nullptr, denv);
    }
    LoadSliceArgs(argvals, best.paramtypes);
    RefSliceArgs(argvals, best.paramtypes, c->line);
    {
        FlagScope rs(reachable, entryreach);
        BindBranchesByRef(argnodes, argvals, best.paramtypes, best.sf, premarks, -1,
                          best.nwritten);
    }
    RecheckArgs(c, cands, best, denv, argnodes, -1, {}, entry);
    // Where phase 2 waits, no argument has met its parameter: a linear
    // variable passed to one that takes it over is the callee's all the
    // same before the body runs, a block of this function written at the
    // call included.
    if (linearused && phase2waits.count(c)) {
        for (size_t i = 0; i < best.nwritten && i < argnodes.size(); i++) {
            if (!HoldsLinear(best.paramtypes[i]) || argvals[i].pointee || !argvals[i].type ||
                !HoldsLinear(argvals[i].type))
                continue;
            auto an = argnodes[i];
            while (auto u = Is<Unary>(an)) {
                if (!u->synth) break;
                an = u->child;
            }
            if (auto id = Is<Ident>(an); id && id->vdef && id->vdef->linear)
                ConsumeVar(id->vdef, an);
        }
    }
    auto argsreach = reachable;
    auto spec = GetOrCreateSpec(best, argvals, c);
    // What the body did to the linear variables around it, on every path it
    // returns by, and to what the checker took for empty.
    LinearAgree(c, "call");
    if (linearused && (spec->fillslinear || spec->inprogress)) NoteLinearFill(c);
    ApplyCalleeShrinks(c, spec, argvals, name, argnodes);
    ApplyCalleeGrows(c, spec, argvals, name);
    if (!phase2waits.count(c)) CallMayPropagate(c, spec, name);
    // A C function's parameters are what they say (§7.10): a read-only
    // reference or slice needs the parameter declared const.
    if (best.sf->isextern) {
        for (size_t i = 0; i < best.paramtypes.size() && i < argvals.size(); i++) {
            auto pt = best.paramtypes[i];
            if (!IsRefOrSlice(pt) || pt->cq || argvals[i].writable)
                continue;
            Error(argnodes[i], cat("extern fn ", name, ": parameter ", best.sf->params[i].name,
                                   " of type ", TypeStr(pt), " takes a writable value; a "
                                   "read-only one needs the parameter declared const (§9.5)"));
        }
    }
    // Arguments the re-check rebound by reference replace the originals.
    c->SetArgNodes(argnodes);
    c->spec = spec;
    if (spec->sf->isrec || spec->sf->issimd) NoteOpaque();
    PropagateEffects(spec);
    CheckCalleeRelative(c, spec, argvals);
    CalleesReturn({ spec }, argsreach);
    WarnDeprecatedCall(*this, c, name, best.sf);
    return CallResult(c, spec, argvals);
}

// Phase 2 of a call (ResolveCall, TryDispatch): each argument checked again
// against its parameter's type as resolution chose it, in order, each
// constructing into a fresh parameter slot rather than curdst; a parameter
// from mi.nwritten on takes its default (AddParamDefaults), checked in the
// default's frame. `skip` is a dispatch position, whose value the cases
// take as it is, where `atskip` checks it instead. Phase 2 starts where the
// call does, at `entry`, unless it waits (Phase2Waits), checking no argument
// and leaving the flow as phase 1 did.
inline void TypeCheck::RecheckArgs(Call *c, vector<SFunction *> &cands, MatchInfo &mi,
                                   FnSpec *denv, vector<Node *> &argnodes, int skip,
                                   const function<void()> &atskip, const FlowMark &entry) {
    auto waits = Phase2Waits(c);
    if (waits) phase2waits.insert(c);
    else RewindFlow(entry);
    DestScope ds(*this, Dest {});
    for (size_t i = 0; i < mi.paramtypes.size(); i++) {
        if ((int)i == skip) {
            atskip();
            continue;
        }
        UnrefForValueParam(argnodes[i], mi.paramtypes[i]);
        // A `&` at a parameter declared as a reference is redundant
        // (§4.1) -- unless it picked this overload or another generic
        // instantiation may need it. RefArg has warned of one to a value
        // that is not fixed-size; a varint's is the i64 it decodes to (§3.6).
        auto &p = mi.sf->params[i];
        if (i < mi.nwritten && UserRefOf(argnodes[i]) && cands.size() == 1 && p.type &&
            !HasGenerics(p.type) && p.type->kind == TY_REF &&
            ClassOf(LoadType(p.type->ref->sub)) == SC_FIXED && !InGenericCode())
            Warn(argnodes[i], cat("redundant &: ", ExprStr(Is<Unary>(argnodes[i])->child),
                                  " is passed by reference without it (§4.1)"));
        if (!waits) {
            auto fi = (int)frames.size() - 1;
            auto calls = frames[fi].cyclecalls;
            if (i < mi.nwritten) CheckArg(argnodes[i], mi.paramtypes[i]);
            else InParamDefault(c, mi, denv, i,
                                [&]() { CheckArg(argnodes[i], mi.paramtypes[i]); });
            CheckCycleInit(mi.paramtypes[i], cat("parameter ", p.name, " of ", mi.sf->name), fi,
                           calls);
        }
        // A by-value non-fixed-size parameter takes a copy of its
        // argument (§4.1), a temporary of the statement whatever the
        // argument names (NoteTemp).
        if (ClassOf(mi.paramtypes[i]) != SC_FIXED) argnodes[i]->nftemp = true;
        // The call's own operands are what later arguments' checks see
        // held (HeldOperands), so a rebound one replaces its original now.
        c->SetArgNode(i, argnodes[i]);
    }
}

// An argument of c checked while c resolved its overload, which c then takes
// as checked rather than checking it against a parameter in its phase 2: at
// a dispatch position, as a builtin's receiver, beside an exemplar's opaque
// value. A call there whose phase 2 waited (Phase2Waits) is checked again in
// full, as it was first, from where that check began: `pre`, or, for a
// caller that has rewound the flow to there itself (`rewound`), here, where
// any other argument is checked again too, for what it does to the flow.
inline void TypeCheck::CheckWaitingArg(Call *c, Node *a, const FlowMark *pre, bool rewound) {
    if (!rewound) {
        if (!phase2waits.count(a)) return;
        RewindFlow(*pre);
    }
    Discovering discovering(*this, c);
    Saved<Node *> full(nowait, a);
    PathScope ps(*this, a);
    CheckV(a, nullptr);
}

// The arguments of c are all taken as phase 1 checked them: where one of
// them is a call that waited, they are checked again in order from `entry`,
// that call in full, unless c waits itself, whose next check does it.
inline void TypeCheck::TakeArgsAsChecked(Call *c, vector<Node *> &argnodes,
                                         const FlowMark &entry) {
    if (Phase2Waits(c)) {
        phase2waits.insert(c);
        return;
    }
    if (none_of(argnodes.begin(), argnodes.end(),
                [&](Node *a) { return phase2waits.count(a) != 0; }))
        return;
    RewindFlow(entry);
    for (auto a : argnodes) CheckWaitingArg(c, a, nullptr, true);
}

// What a call's callees do once its arguments are checked again: one, or a
// dispatch's cases, alternatives of one call (TryDispatch). The optionals
// any may rebind are rebound, and the call returns where any of them may --
// one whose record is not read yet, a back edge's in its cycle's first
// round, may.
inline void TypeCheck::CalleesReturn(const vector<FnSpec *> &specs, bool argsreach) {
    auto mayreturn = false;
    for (auto sp : specs) {
        ApplyCalleeRebinds(sp);
        auto rec = RecordOf(sp);
        mayreturn = mayreturn || !rec || rec->mayreturn;
    }
    reachable = reachable && argsreach && mayreturn;
}

// A control construct whose branches are all storage, or references, binds
// each by reference at a reference parameter (§4.1), and one whose branches
// are arrays views each whole at a slice parameter (§6.4), as a slice
// parameter views the temporary array a [] is there (§4.2): the argument is
// checked as that reference or slice, rooted where its branches are or at
// that temporary, before the specialization and the callee's effects are
// keyed on it; phase 2 checks it so again, in order with the other
// arguments. `skip` is a dispatch position, whose value the cases take as it
// is; the arguments from `end` on are defaults, which AddParamDefaults binds
// as it checks them. `premarks`: where the check of each construct among
// the arguments began.
inline void TypeCheck::BindBranchesByRef(vector<Node *> &argnodes, vector<Val> &argvals,
                                         const vector<TypeExpr *> &paramtypes, SFunction *sf,
                                         const ArgMarks &premarks, int skip, size_t end) {
    for (size_t i = 0; i < paramtypes.size() && i < argvals.size() && i < end; i++)
        if ((int)i != skip)
            BindBranchByRef(argnodes[i], argvals[i], paramtypes[i], sf->params[i].type,
                            MarkOf(premarks, i));
}

// One argument of those, for a parameter of type pt, `declared` as written
// (null where it is untyped): arrays of different types join as a slice only
// at a parameter declared a slice. One that does not bind the branches takes
// the construct's copy, which makes their `&` redundant. A construct is
// checked from `pre`, where its first check began, and leaves the flow alone
// (Recheck); a [] has none to give.
inline void TypeCheck::BindBranchByRef(Node *&n, Val &v, TypeExpr *pt, TypeExpr *declared,
                                       const FlowMark *pre) {
    if (!declared || declared->kind != TY_SLICE) NoArrayJoin(v);
    auto byref = v.storagebranches && pt->kind == TY_REF && pt->ref->lenstorage < 0;
    if (!byref) RefCopyWarnings(v);
    if (!byref && !ViewedWhole(n, v, pt)) return;
    auto check = [&]() {
        DestScope ds(*this, Dest {});
        SlotScope ss(*this, false);
        FlagScope q(quiet, true);
        v = CheckValue(n, pt, true);
    };
    if (pre) Recheck(*pre, check);
    else check();
}

// Tries each candidate on the arguments as ResolveCall ranks them: the best
// of those that convert no integer argument to a float, in `tied` (more than
// one where they rank alike), and those that do, in `converting`; why each
// other one fails is appended to `failures`, where given.
inline void TypeCheck::MatchCandidates(Call *c, vector<SFunction *> &cands, FnSpec *env,
                                       vector<Val> &argvals, vector<MatchInfo> &tied,
                                       vector<MatchInfo> &converting, string *failures,
                                       string_view name) {
    for (auto sf : cands) {
        MatchInfo mi;
        mi.sf = sf;
        mi.env = env;
        string why;
        if (!TryMatch(sf, c, argvals, mi, why, true)) {
            if (failures)
                Append(*failures, "\n  candidate ", name, " at ", Where(sf->line), ": ", why);
            continue;
        }
        if (mi.tier == MatchInfo::INTTOFLOAT) {
            converting.push_back(mi);
        } else if (tied.empty() || mi.tier < tied[0].tier) {
            tied = { mi };
        } else if (mi.tier == tied[0].tier) {
            tied.push_back(mi);
        }
    }
}

// An f32 destination can choose the computation width of an otherwise
// unconstrained floating generic call (§7.7). Resolve normally first: the
// context never rescues a failed/ambiguous call or selects another overload.
// Remember eligibility even without context, so an outer call can pass its
// eventual f32 parameter type down during phase 2. The value itself remains
// typed f64 for ordinary overload selection, casts and inferred bindings.
inline void TypeCheck::ContextualFloatCall(Call *c, vector<SFunction *> &cands, FnSpec *env,
                                           vector<Node *> &argnodes, vector<Val> &argvals,
                                           MatchInfo &best, TypeExpr *expected,
                                           string_view name) {
    auto sf = best.sf;
    if (sf->isextern || sf->rets.size() != 1 || sf->rets[0]->kind != TY_GENERIC) return;
    auto generic = sf->rets[0]->named->name;
    auto own = false;
    for (size_t i = 0; i < sf->generics.size(); i++) {
        if (sf->generics[i].name != generic) continue;
        if (i < c->tyargs.size()) return;   // An explicit type argument commits it.
        own = true;
    }
    if (!own) return;
    auto bindings = best.bindings;
    auto floating = false;
    auto narrow = ast.flttypes[FS_F32];
    for (auto &[n, t] : bindings) {
        if (n != generic) continue;
        if (t->kind != TY_FLT || IsF32(t)) return;
        t = narrow;
        floating = true;
    }
    if (!floating) return;   // Context never makes an integer call floating.

    auto trial = argvals;
    auto seen = false;
    for (size_t i = 0; i < sf->params.size(); i++) {
        auto pt = sf->params[i].type;
        if (!pt || !NamesGeneric(pt, generic)) continue;
        // References, containers and defaults keep their own types. Only a
        // bare value parameter can provide this floating computation width.
        if (pt->kind != TY_GENERIC || i >= best.nwritten) return;
        auto &av = argvals[i];
        // Leave typed-argument unification alone, including integer/float
        // mixtures: context must not make their argument order significant.
        auto integer = IsIntT(av.type) &&
                       (av.ck == CK_INT || av.unsized || av.litint || av.flexint);
        if (!LitFloat(av) && !integer && !contextualfloats.count(argnodes[i])) return;
        // Use typed f32 values for the trial. Its chosen specialization has
        // no literal parameters for T, just as an explicit <f32> would.
        trial[i] = Val {};
        trial[i].type = narrow;
        seen = true;
    }
    if (!seen) return;
    vector<MatchInfo> tied, converting;
    MatchCandidates(c, cands, env, trial, tied, converting, nullptr, name);
    // A concrete f32 overload, a newly ambiguous set, or another changed
    // binding is a boundary: narrowing must never redirect this call.
    if (tied.size() != 1 || tied[0].sf != sf ||
        !BindingsEq(tied[0].bindings, bindings)) return;
    contextualfloats.insert(c);
    if (expected && IsF32(expected)) best = tied[0];
}

// Whether two resolutions of a call chose alike: the same function, with the
// same parameter types, bindings (a generic one's inference, §7.7) and
// literal parameters.
inline bool TypeCheck::SameMatch(MatchInfo &a, MatchInfo &b) {
    if (a.sf != b.sf || a.nwritten != b.nwritten || a.litparams != b.litparams ||
        a.paramtypes.size() != b.paramtypes.size() || !BindingsEq(a.bindings, b.bindings))
        return false;
    for (size_t k = 0; k < a.paramtypes.size(); k++)
        if (!TypeEq(a.paramtypes[k], b.paramtypes[k])) return false;
    return true;
}

// The followed casts (§6.3) among a call's written arguments, each judged by
// resolving the call without it (§7.1): `resolves` says whether the call,
// given the arguments with the casts in question deleted, comes to the
// choice it made, best -- for a dispatch, the case of each variant (§8.2).
// The argument then meets its parameter as a value meets a typed
// destination (JudgeCastAt). Where overloads or generic parameters resolve
// the arguments together, the arguments whose values would differ without
// their casts (casttyped) are resolved without all of them as well: two may
// both go where the call resolves alike all three ways, and where it does
// not without both, one may, the later one where it can; more are not
// judged.
inline void TypeCheck::JudgeCallCasts(vector<SFunction *> &cands, MatchInfo &best,
                                      vector<Node *> &argnodes, vector<Val> &argvals,
                                      const function<bool(vector<Val> &)> &resolves) {
    if (castalts.empty()) return;
    auto any = false;
    for (size_t i = 0; i < best.nwritten && i < argnodes.size(); i++)
        if (castalts.count(argnodes[i])) { any = true; break; }
    if (!any) return;
    auto without = [&](const vector<size_t> &deleted) {
        auto trial = argvals;
        for (auto i : deleted) {
            auto &a = castalts[argnodes[i]];
            trial[i] = a.pending ? a.alt : a.raw;
        }
        return resolves(trial);
    };
    auto joint = cands.size() > 1 || !best.bindings.empty();
    for (auto &p : best.sf->params) joint = joint || !p.type || HasGenerics(p.type);
    vector<size_t> differing;
    for (size_t i = 0; i < best.nwritten && i < argnodes.size(); i++)
        if (casttyped.count(argnodes[i])) differing.push_back(i);
    auto together = !joint || differing.size() < 2 || (differing.size() == 2 && without(differing));
    auto pair = !together && differing.size() == 2;
    auto later = pair && without({ differing[1] });
    for (size_t i = 0; i < best.nwritten && i < argnodes.size(); i++) {
        auto it = castalts.find(argnodes[i]);
        if (it == castalts.end()) continue;
        auto a = it->second;
        auto ok = without({ i });
        if (ok && casttyped.count(argnodes[i]) && !together)
            ok = pair && (i == differing[1] || !later);
        if (ok) JudgeCastAt(argnodes[i], best.paramtypes[i], DecayRef(argvals[i]));
        else CastVerdict(a, "");
    }
}

inline bool TypeCheck::TryMatch(SFunction *sf, Call *c, vector<Val> &argvals, MatchInfo &mi,
                                string &why, bool defaults) {
    auto P = sf->params.size();
    auto N = argvals.size();
    auto R = P;   // The parameters without a default, which every call gives.
    if (defaults)
        for (R = 0; R < P && !sf->params[R].defaultval;) R++;
    // The arguments bind the parameters in order, and any function values
    // for the leftover generics come after them (§7.6), which leaves the
    // parameters from there on to their defaults.
    auto K = std::min(N, P);
    while (K > R && argvals[K - 1].type == fntype) K--;
    if (K < R) {
        why = cat("too few arguments: ", (int64_t)K, " given, ", R < P ? "at least " : "",
                  (int64_t)R, " needed");
        return false;
    }
    for (auto i = K; i < N; i++) {
        if (argvals[i].type != fntype) { why = "too many arguments"; return false; }
    }
    mi.nwritten = K;
    if (c->tyargs.size() > sf->generics.size()) {
        why = "too many explicit type arguments";
        return false;
    }
    for (size_t i = 0; i < c->tyargs.size(); i++) {
        if (sf->generics[i].integer) {
            why = "integer generic parameters must be inferred from array arguments";
            return false;
        }
        auto t = Subst(c->tyargs[i]);
        ValidateType(t, c->line, VT_LOCAL);
        mi.bindings.push_back({ sf->generics[i].name, t });
    }
    mi.paramtypes.resize(P);
    // A literal argument (or a literal parameter passed on) to a parameter
    // whose type is a bare type variable no typed argument binds, or that
    // is untyped, stays a literal inside the specialization (§7.7): the
    // variable binds to the literal's default type, and the parameter
    // reads as a constant of unknown value that adapts where it is used.
    auto owngeneric = [&](TypeExpr *t) {
        if (!t || t->kind != TY_GENERIC) return false;
        for (auto &g : sf->generics) if (g.name == t->named->name) return true;
        return false;
    };
    auto isliteral = [](const Val &av) { return av.ck != CK_NONE || av.unsized; };
    set<string_view> litbound;   // Type variables bound by literals alone.
    auto paramsok = [&]() {
        // The callee's own generic names must not resolve to same-named
        // enclosing bindings while unifying (the recursive-generic case).
        Saved<const vector<GenericParam> *> ex(ownexclude, &sf->generics);
        // Trying a candidate records nothing: the chosen overload's
        // argument re-check does.
        FlagScope lr(litrecord, false);
        // A literal argument adapts to whatever type the other arguments
        // give a type parameter (§3.1), so they unify after the typed ones:
        // a float one first, whose type an integer one converts to (§6.3).
        // A float of literals and integers adapts as a float literal does,
        // a construct of integer constants as they do (§6.4), and an array
        // literal of either kind as its elements do (§4.2). A [] or
        // null binds nothing: it takes the type all the others give its
        // parameter, after them (§7.7).
        auto late = [&](const Val &av) {
            if (av.emptyarr || av.isnull) return 3;
            if (av.litelems) return ArrayLeaf(av.type)->kind == TY_FLT ? 1 : 2;
            return LitFloat(av) ? 1 : isliteral(av) || av.litint || av.flexint ? 2 : 0;
        };
        vector<size_t> order;
        for (auto k = 0; k < 4; k++)
            for (size_t i = 0; i < K; i++) if (late(argvals[i]) == k) order.push_back(i);
        for (auto i : order) {
            auto &p = sf->params[i];
            auto &av = argvals[i];
            auto unsized = false;
            if (isliteral(av) && !p.isvar && !sf->isextern) {
                if (!p.type) {
                    unsized = true;
                } else if (owngeneric(p.type)) {
                    auto name = p.type->named->name;
                    auto bound = false;
                    for (auto &[n, t] : mi.bindings) bound |= n == name;
                    unsized = !bound || litbound.count(name);
                    if (unsized) litbound.insert(name);
                }
            }
            if (unsized) mi.litparams.push_back((int)i);
            if (!p.type) {
                // Untyped parameter: an anonymous type variable (§7.1),
                // bound to the argument's exact type — a reference
                // argument binds as a reference, like `<T>` does.
                if (av.type == fntype) {
                    why = "function values bind to generic parameters, not untyped ones";
                    return false;
                }
                auto nt = NaturalType(av);
                if (!nt) {
                    why = cat("cannot infer a type for argument ", (int64_t)i + 1);
                    return false;
                }
                // Only a parameter declared linear takes a linear value over.
                if (nt->lq) nt = ast.BorrowedOf(nt);
                mi.paramtypes[i] = nt;
                mi.tier = std::max(mi.tier, 1);
                continue;
            }
            auto ct = UnifyArg(p.type, av, mi.bindings, mi.tier);
            if (!ct) {
                auto st = SubstOwn(p.type, mi.bindings);
                auto at = st && st->kind == TY_REF ? StorageType(av) : av.type;
                why = cat("argument ", (int64_t)i + 1, ": cannot pass ", TypeStr(at), " as ",
                          TypeStr(p.type));
                if (st && st->lq && !at->lq)
                    Append(why, ": a plain value carries no obligation, which only a function "
                                "declared to return a linear value, or a trusted fn, begins");
                string litwhy;
                auto tofloat = false;
                if (av.litelems && st && !LitElemsAt(av, st, tofloat, &litwhy) &&
                    !litwhy.empty())
                    Append(why, ": ", litwhy);
                return false;
            }
            mi.paramtypes[i] = ct;
        }
        return true;
    }();
    if (!paramsok) return false;
    // Leftover generics bind function values, in order (§7.6).
    vector<string_view> unbound;
    for (auto &g : sf->generics) {
        auto found = false;
        for (auto &[n, t] : mi.bindings) {
            if (n != g.name) continue;
            if (g.integer != (t->kind == TY_CONSTARG)) {
                why = cat("wrong kind of argument for generic parameter ", g.name);
                return false;
            }
            found = true;
        }
        if (!found && g.integer) {
            why = cat("cannot infer integer generic parameter ", g.name, " from a statically-sized array argument");
            return false;
        }
        if (!found) unbound.push_back(g.name);
    }
    // A left-out parameter has the type the arguments give it: its default
    // is a value of that type, and decides no type variable itself (§7.1).
    auto undecided = [&](string_view g) {
        for (auto i = K; i < P; i++) {
            if (!NamesGeneric(sf->params[i].type, g)) continue;
            why = cat("cannot infer ", g, ", which the default of parameter ",
                      sf->params[i].name, " does not decide (use explicit <...>)");
            return true;
        }
        return false;
    };
    auto need = (N - K) + (c->trailing ? 1 : 0);
    if (unbound.size() != need) {
        if (!need)
            for (auto g : unbound) if (undecided(g)) return false;
        why = need ? cat((int64_t)need, " function value(s) for ",
                         (int64_t)unbound.size(), " unbound generic parameter(s)")
                   : "cannot infer all generic parameters (use explicit <...>)";
        return false;
    }
    for (size_t k = 0; K + k < N; k++)
        mi.fnvals.push_back({ unbound[k], argvals[K + k].fnv });
    if (c->trailing) {
        FnValBind fb;
        fb.fv = c->trailing;
        fb.env = frames.back().lexspec;
        mi.fnvals.push_back({ unbound.back(), fb });
    }
    // The left-out parameters' types, as the arguments made them. A type
    // variable a function value took leaves one undecided as well.
    for (auto i = K; i < P; i++) {
        TypeExpr *pt;
        {
            Saved<const vector<GenericParam> *> ex(ownexclude, &sf->generics);
            pt = Subst(sf->params[i].type);
        }
        auto ct = DeclType(sf->params[i].type, SubstOwn(pt, mi.bindings));
        if (HasGenerics(ct)) {
            for (auto g : unbound) if (undecided(g)) return false;
            why = cat("cannot infer the type of parameter ", sf->params[i].name,
                      ", which its default does not decide (use explicit <...>)");
            return false;
        }
        mi.paramtypes[i] = ct;
    }
    return true;
}

// The type an argument value contributes to inference; null when it has
// none ([] and null literals).
inline TypeExpr *TypeCheck::NaturalType(const Val &av) {
    if (av.emptyarr || av.isnull) return nullptr;
    if (av.strlit) return cu8slice;
    return av.type;
}

// Makes parameter type pt concrete against argument av, binding this
// call's own generics into b. Returns null when it cannot match. A
// reference argument that fails to match as a reference retries as its
// pointee (transparency).
inline TypeExpr *TypeCheck::UnifyArg(TypeExpr *pt, Val &av,
                                     vector<pair<string_view, TypeExpr *>> &b, int &tier) {
    auto nbind = b.size();
    if (auto ct = UnifyArgRaw(pt, av, b, tier)) return ct;
    if (IsPlainRef(av.type)) {
        b.resize(nbind);  // Discard bindings from the failed attempt.
        auto dv = DecayRef(av);
        if (auto ct = UnifyArgRaw(pt, dv, b, tier)) return ct;
    }
    return nullptr;
}

inline TypeExpr *TypeCheck::UnifyArgRaw(TypeExpr *pt, Val &av,
                                        vector<pair<string_view, TypeExpr *>> &b, int &tier) {
    auto written = pt;
    pt = Subst(pt);  // Enclosing functions' generics are already bound.
    auto own = [&]() {
        auto ct = SubstOwn(pt, b);
        return ct ? DeclType(written, ct) : ct;
    };
    if (av.isnull) {
        auto ct = own();
        if (!ct || HasGenerics(ct) || (!IsOptional(ct) && !IsIndexOpt(ct))) return nullptr;
        tier = std::max(tier, 2);
        return ct;
    }
    // A [] takes an array parameter's type, and at a slice parameter is a
    // temporary array of its elements, viewed whole (§4.2).
    if (av.emptyarr) {
        auto ct = own();
        if (!ct || HasGenerics(ct) || (ct->kind != TY_ARRAY && ct->kind != TY_SLICE))
            return nullptr;
        tier = std::max(tier, 2);
        return ct;
    }
    // An lvalue meeting a reference parameter binds by reference (§4.1),
    // so a generic pointee unifies with the argument's own type. So does
    // a control construct whose branches are all storage, or references,
    // each branch binding by reference (BindBranchesByRef).
    if ((av.lvalue || av.storagebranches) && pt->kind == TY_REF && pt->ref->lenstorage < 0 &&
        av.type->kind != TY_REF) {
        Val rv = av;
        auto st = StorageType(av);
        // A reference to a linear value's storage borrows it (BindsRef).
        if (st->lq && st->kind != TY_SLICE) st = ast.BorrowedOf(st);
        rv.type = ast.RefTo(st, pt->line);
        rv.lvalue = false;
        return UnifyArgRaw(pt, rv, b, tier);
    }
    auto at = NaturalType(av);
    // A parameter not declared linear borrows a linear argument, as its plain
    // type, which is what binds a type variable too.
    if (at && at->lq && !pt->lq) at = ast.BorrowedOf(at);
    auto hadgen = HasGenerics(pt);
    if (hadgen) {
        auto extent_mismatch = false;
        if (!BindTypes(pt, at, b, &extent_mismatch)) {
            // The one shape-changing coercion generics see through:
            // whole-array arguments to slice parameters (§3.10).
            if (pt->kind == TY_SLICE && at->kind == TY_ARRAY)
                BindTypes(pt->sub, at->arr->sub, b, &extent_mismatch);
        }
        if (extent_mismatch) return nullptr;
    }
    auto ct = own();
    if (!ct || HasGenerics(ct)) return nullptr;
    if (TopConstEq(at, ct)) {
        if (hadgen) tier = std::max(tier, 1);
        return ct;
    }
    Val tmp = av;
    auto tofloat = IsIntT(at) && ct->kind == TY_FLT;
    if (av.litelems)
        if (auto lt = LitElemsAt(av, ct, tofloat)) tmp.type = lt;
    if (!FitsAt(tmp, ct)) return nullptr;
    tier = std::max(tier, tofloat ? MatchInfo::INTTOFLOAT : 2);
    return ct;
}

// The array type a literal of adaptable elements (Val::litelems) is at a
// destination of type dt: its own, with the elements dt has at its depth of
// nesting where its constants fit them, as each would there (§3.1, §6.3). An
// integer one converting to a float sets tofloat. Null where dt has no such
// elements, and then `why` says what does not fit.
inline TypeExpr *TypeCheck::LitElemsAt(const Val &av, TypeExpr *dt, bool &tofloat, string *why) {
    auto leaf = ArrayLeaf(av.type);
    auto d = dt;
    for (auto t = av.type; t->kind == TY_ARRAY; t = t->arr->sub) {
        if (t->arr->akind != A_FIXED) return nullptr;
        if (d->kind == TY_ARRAY) d = d->arr->sub;
        else if (d->kind == TY_SLICE) d = d->sub;
        else return nullptr;
    }
    if (d->kind == TY_INT) {
        if (leaf->kind != TY_INT) return nullptr;
        if (!FitsIntStorage(av.litlo, false, d->intstorage) ||
            !FitsIntStorage(av.lithi, false, d->intstorage)) {
            if (why)
                *why = av.litlo == av.lithi
                           ? cat("constant ", av.litlo, " does not fit ", TypeStr(d))
                           : cat("its constants ", av.litlo, " to ", av.lithi, " do not all fit ",
                                 TypeStr(d));
            return nullptr;
        }
    } else if (d->kind == TY_FLT) {
        if (leaf->kind != TY_INT && leaf->kind != TY_FLT) return nullptr;
        tofloat = leaf->kind == TY_INT;
    } else {
        return nullptr;
    }
    std::function<TypeExpr *(TypeExpr *)> rebuild = [&](TypeExpr *t) {
        if (t->kind != TY_ARRAY) return d;
        return ast.ArrayOf(rebuild(t->arr->sub), A_FIXED, t->line, t->arr->size);
    };
    return rebuild(av.type);
}

inline bool TypeCheck::HasOpaque(TypeExpr *t) {
    switch (t->kind) {
        case TY_GENERIC: return t->named->opaque;
        case TY_STRUCT: for (auto a : t->struc->args) if (HasOpaque(a)) return true; return false;
        case TY_ENUM:   for (auto a : t->enu->args) if (HasOpaque(a)) return true; return false;
        case TY_ARRAY:  return HasOpaque(t->arr->sub);
        case TY_SLICE:  return HasOpaque(t->sub);
        case TY_REF:    return HasOpaque(t->ref->sub);
        case TY_VARIANT: return HasOpaque(t->var->adt);
        default: return false;
    }
}

inline bool TypeCheck::HasGenerics(TypeExpr *t) {
    switch (t->kind) {
        case TY_GENERIC: return !t->named->opaque;
        case TY_STRUCT: for (auto a : t->struc->args) if (HasGenerics(a)) return true; return false;
        case TY_ENUM:   for (auto a : t->enu->args) if (HasGenerics(a)) return true; return false;
        case TY_ARRAY:  return !t->arr->sizeparam.empty() || HasGenerics(t->arr->sub);
        case TY_SLICE:  return HasGenerics(t->sub);
        case TY_REF:    return HasGenerics(t->ref->sub);
        case TY_VARIANT: return HasGenerics(t->var->adt);
        case TY_FN:
            for (auto a : t->fn->args) if (HasGenerics(a)) return true;
            for (auto r : t->fn->rets) if (HasGenerics(r)) return true;
            return false;
        default: return false;
    }
}

// Structural binding of pt's generic leaves against concrete at. Loose:
// the caller re-validates with FitsAt after substitution.
inline bool TypeCheck::BindTypes(TypeExpr *pt, TypeExpr *at,
                                 vector<pair<string_view, TypeExpr *>> &b, bool *extent_mismatch) {
    switch (pt->kind) {
        case TY_GENERIC: {
            auto name = pt->named->name;
            auto bindto = at;
            if (pt->named->varmode) {
                if (at->kind != TY_ENUM) return false;
                if (at->enu->varmode) {
                    bindto = ast.EnumOf(at->enu->en, at->enu->args, false, at->line);
                    if (at->cq) bindto = ast.ConstOf(bindto);
                    if (at->lq) bindto = ast.LinearOf(bindto);
                }
            }
            // `linear T` binds T to the plain type.
            if (pt->lq && bindto->lq) bindto = ast.BorrowedOf(bindto);
            for (auto &[n, t] : b)
                if (n == name) return TypeEq(t, bindto);
            b.push_back({ name, bindto });
            return true;
        }
        case TY_STRUCT:
            if (at->kind != TY_STRUCT || at->struc->st != pt->struc->st ||
                at->struc->args.size() != pt->struc->args.size()) return false;
            for (size_t i = 0; i < pt->struc->args.size(); i++)
                if (!BindTypes(pt->struc->args[i], at->struc->args[i], b, extent_mismatch)) return false;
            return true;
        case TY_ENUM:
            if (at->kind != TY_ENUM || at->enu->en != pt->enu->en ||
                at->enu->args.size() != pt->enu->args.size()) return false;
            for (size_t i = 0; i < pt->enu->args.size(); i++)
                if (!BindTypes(pt->enu->args[i], at->enu->args[i], b, extent_mismatch)) return false;
            return true;
        case TY_ARRAY: {
            if (at->kind != TY_ARRAY || at->arr->akind != pt->arr->akind) return false;
            auto name = pt->arr->sizeparam;
            if (!name.empty()) {
                auto mismatch = [&] { if (extent_mismatch) *extent_mismatch = true; return false; };
                if (!at->arr->sizeparam.empty()) return mismatch();
                auto size = ArraySize(at->arr);
                if (size < 0) return mismatch();
                TypeExpr *bound = nullptr;
                for (auto &[n, t] : b) if (n == name) { bound = t; break; }
                if (bound) {
                    if (bound->kind != TY_CONSTARG || bound->constarg != size) return mismatch();
                } else {
                    auto arg = ast.NewType(TY_CONSTARG, pt->line);
                    arg->constarg = size;
                    b.push_back({ name, arg });
                }
            }
            return BindTypes(pt->arr->sub, at->arr->sub, b, extent_mismatch);
        }
        case TY_SLICE:
            if (at->kind != TY_SLICE) return false;
            return BindTypes(pt->sub, at->sub, b, extent_mismatch);
        case TY_REF:
            if (at->kind != TY_REF) return false;
            return BindTypes(pt->ref->sub, at->ref->sub, b, extent_mismatch);
        case TY_VARIANT: {
            if (at->kind != TY_VARIANT || at->var->name != pt->var->name) return false;
            return BindTypes(pt->var->adt, at->var->adt, b, extent_mismatch);
        }
        default:
            return TypeEq(pt, at);
    }
}

inline TypeExpr *TypeCheck::SubstOwn(TypeExpr *pt, vector<pair<string_view, TypeExpr *>> &b) {
    TypeExpr *r = nullptr;
    WithBindings(b, [&]() { r = Subst(pt); });
    return r;
}

// Case-function tag dispatch (§8.2): calling an overload set of variant
// types with the ADT (or a reference to it) dispatches on the tag.
// Returns a Val with null type when no dispatch position exists.
inline Val TypeCheck::TryDispatch(Call *c, vector<SFunction *> &cands, FnSpec *env,
                                  vector<Node *> &argnodes, vector<Val> &argvals,
                                  string_view name, const FlowMark &entry,
                                  const ArgMarks &premarks) {
    auto entryreach = entry.flow.reachable;
    auto found = -1;
    vector<MatchInfo> matches;  // Per variant, for the found position.
    TypeExpr *enumtype = nullptr;
    auto byref = false;
    // The ADT the argument vals[pos] is, if any, and whether the cases take
    // its payload by reference.
    auto adtat = [&](const vector<Val> &vals, size_t pos, bool &isref) -> TypeExpr * {
        auto at = vals[pos].type;
        TypeExpr *et = nullptr;
        isref = false;
        if (at->kind == TY_ENUM) {
            et = at;
            // A control construct whose branches are all storage passes
            // them by reference, as that storage would be (§4.1).
            isref = vals[pos].storagebranches;
        } else if (IsPlainRef(at) && at->ref->sub->kind == TY_ENUM) {
            et = at->ref->sub;
            isref = true;
        }
        // Fixed-mode payloads pass by copy even through a reference, for
        // the same soundness reason as match binders (§3.5).
        isref = isref && et && et->enu->varmode;
        return et;
    };
    // Whether each variant of et, passed at pos among vals, matches exactly
    // one case, which vm collects. A dispatched call evaluates its arguments
    // once, before the tag picks the case, so the cases get every argument
    // written, and none of their defaults (§8.2): only `defaults` tries
    // with them, to say so. A case converting an integer argument to a
    // float counts only where no other matches (ResolveCall). A case takes
    // the variant, or a reference to it: an overload taking the whole ADT
    // at pos is an ordinary candidate, which the variant reaches only by
    // converting back to the ADT, and a case of it would be handed the
    // payload where it takes the ADT. It gets the call where dispatch does
    // not, as the integer-to-float last resort among them (ResolveCall).
    // Like a match, which needs an arm (CheckMatch), a dispatch needs a
    // case, so an enum without variants dispatches nowhere.
    auto dispatches = [&](vector<Val> &vals, size_t pos, TypeExpr *et, bool isref,
                          bool defaults, vector<MatchInfo> &vm) {
        if (et->enu->en->variants.empty()) return false;
        for (auto &var : et->enu->en->variants) {
            auto vt = ast.VariantTypeOf(et, &var, c->line);
            auto saved = vals[pos];
            vals[pos].type = isref ? ast.RefTo(vt, c->line) : vt;
            MatchInfo onlymatch, onlyconverting;
            auto count = 0, converting = 0;
            for (auto sf : cands) {
                MatchInfo mi;
                mi.sf = sf;
                mi.env = env;
                string why;
                if (!TryMatch(sf, c, vals, mi, why, defaults)) continue;
                auto pt = mi.paramtypes[pos];
                if ((pt->kind == TY_REF ? pt->ref->sub : pt)->kind != TY_VARIANT) continue;
                if (mi.tier == MatchInfo::INTTOFLOAT) {
                    onlyconverting = mi;
                    converting++;
                } else {
                    onlymatch = mi;
                    count++;
                }
            }
            vals[pos] = saved;
            if (!count) {
                count = converting;
                onlymatch = onlyconverting;
            }
            if (count != 1) return false;
            vm.push_back(onlymatch);
        }
        return true;
    };
    auto withdefaults = false;
    for (size_t pos = 0; pos < argvals.size(); pos++) {
        auto isref = false;
        auto et = adtat(argvals, pos, isref);
        if (!et) continue;
        vector<MatchInfo> vm;
        if (!dispatches(argvals, pos, et, isref, false, vm)) {
            vector<MatchInfo> unused;
            withdefaults = withdefaults || dispatches(argvals, pos, et, isref, true, unused);
            continue;
        }
        if (found >= 0)
            Error(c, cat("call to ", name, " could dispatch on more than one argument "
                         "(v1 allows a single dispatch position)"));
        found = (int)pos;
        matches = std::move(vm);
        enumtype = et;
        byref = isref;
    }
    if (found < 0) {
        if (withdefaults)
            Error(c, cat("call to ", name, " dispatches on a variant only with every argument "
                         "written: a dispatched call passes no case's defaults (§8.2)"));
        return Val {};
    }
    // Without a cast, the call resolves as it does where no overload takes
    // it (ResolveCall) and it dispatches at the same position, each variant
    // to the same case.
    JudgeCallCasts(cands, matches[0], argnodes, argvals, [&](vector<Val> &trial) {
        vector<MatchInfo> ties, conv;
        MatchCandidates(c, cands, env, trial, ties, conv, nullptr, name);
        if (!ties.empty()) return false;
        auto alike = false;
        for (size_t pos = 0; pos < trial.size(); pos++) {
            auto isref = false;
            auto et = adtat(trial, pos, isref);
            vector<MatchInfo> vm;
            if (!et || !dispatches(trial, pos, et, isref, false, vm)) continue;
            if ((int)pos != found) return false;
            alike = true;
            for (size_t vi = 0; vi < vm.size(); vi++)
                alike = alike && SameMatch(vm[vi], matches[vi]);
        }
        return alike;
    });
    if (ClassOf(enumtype) == SC_RESIZABLE)
        Error(c, "dispatching a resizable ADT payload is not supported by the C backend "
                 "yet; match its tag without a payload binder, or use a standalone "
                 "resizable struct");
    // The cases take the payload as match binders do (§8.1): a fixed-mode one
    // by value only, and one holding self-relative references by reference.
    auto en = enumtype->enu->en;
    for (size_t vi = 0; vi < en->variants.size(); vi++) {
        auto vt = ast.VariantTypeOf(enumtype, &en->variants[vi], c->line);
        if (matches[vi].paramtypes[found]->kind == TY_REF) {
            if (!enumtype->enu->varmode)
                Error(c, cat("cannot pass the payload of fixed-mode ", en->name,
                             " by reference to a case of ", name, " (§3.5); take it by "
                             "value: ", TypeStr(vt)));
        } else if (HasRelRefT(vt)) {
            Error(c, cat("cannot copy the payload of ", en->variants[vi].name, ", which "
                         "contains self-relative references, into a case of ", name,
                         " taking it by value (§3.9); take it by reference: ", TypeStr(vt),
                         "&"));
        }
    }
    // Phase 2 checks the dispatch argument against no parameter: a construct
    // dispatched by reference binds its branches so here, and the copy a
    // construct dispatched by value would take of a branch is reported here.
    auto bindsbranches = byref && !IsPlainRef(argvals[found].type);
    auto bind = [&]() {
        DestScope ds(*this, Dest {});
        SlotScope ss(*this, false);
        argvals[found] = CheckValue(argnodes[found], ast.RefTo(enumtype, c->line), true);
    };
    if (bindsbranches) {
        if (auto pre = MarkOf(premarks, (size_t)found)) Recheck(*pre, bind);
        else bind();
    }
    if (argvals[found].implicitcopy) ImplicitCopyError(argvals[found].implicitcopy);
    RefCopyWarnings(argvals[found]);
    {
        FlagScope rs(reachable, entryreach);
        BindBranchesByRef(argnodes, argvals, matches[0].paramtypes, matches[0].sf, premarks,
                          found);
    }
    // Phase 2 for the arguments, in order: the dispatch argument as it was
    // checked first, a call whose phase 2 waited there in full, and the
    // others against their parameters, the same for every case.
    RecheckArgs(c, cands, matches[0], nullptr, argnodes, found, [&]() {
        if (!phase2waits.count(c)) {
            if (bindsbranches) bind();
            else CheckWaitingArg(c, argnodes[found], nullptr, true);
        }
        // Value cases receive an enum snapshot before later arguments. A
        // reference case retains the original storage instead.
        auto byreference = false;
        for (auto &mi : matches) byreference |= mi.paramtypes[found]->kind == TY_REF;
        RecordVal(argnodes[found], byreference ? argvals[found] : DecayRef(argvals[found]));
    }, entry);
    auto argsreach = reachable;
    // Specialize every arm; return types and the other parameters must
    // agree across the set. One case runs, so the cases are alternatives,
    // like a match's arms (CheckMatch): each is specialized from the flow
    // the arguments leave, what it finds of the variables outside it
    // included (§7.5), and the call leaves the join of the flows of the
    // cases that may return.
    c->dispatcharg = found;
    LoadSliceArgs(argvals, matches[0].paramtypes);
    RefSliceArgs(argvals, matches[0].paramtypes, c->line);
    vector<Val> armvals = argvals;
    FnSpec *first = nullptr;
    auto argsflow = SaveFlow();
    FlowState joined;
    for (size_t vi = 0; vi < en->variants.size(); vi++) {
        auto &mi = matches[vi];
        auto vt = ast.VariantTypeOf(enumtype, &en->variants[vi], c->line);
        armvals[found] = argvals[found];
        armvals[found].type = byref ? ast.RefTo(vt, c->line) : vt;
        if (byref && mi.paramtypes[found]->kind != TY_REF && HoldsPlainRef(vt))
            armvals[found] = DecayRef(armvals[found]);
        RestoreFlow(argsflow);
        CapabilityCheckCall(*this, c, mi.sf);
        auto spec = GetOrCreateSpec(mi, armvals, c);
        if (linearused && (spec->fillslinear || spec->inprogress)) NoteLinearFill(c);
        ApplyCalleeShrinks(c, spec, armvals, name, argnodes);
        ApplyCalleeGrows(c, spec, armvals, name);
        if (!phase2waits.count(c)) CallMayPropagate(c, spec, name);
        auto flow = SaveFlow();
        auto rec = RecordOf(spec);
        flow.reachable = flow.reachable && (!rec || rec->mayreturn);
        joined = vi ? JoinFlow(joined, flow) : flow;
        if (first) {
            if (spec->rets.size() != first->rets.size())
                Error(c, cat("case functions of ", name, " disagree on return counts"));
            for (size_t r = 0; r < spec->rets.size(); r++)
                if (!TypeEq(spec->rets[r], first->rets[r]))
                    Error(c, cat("case functions of ", name, " disagree on return types: ",
                                 TypeStr(spec->rets[r]), " vs ", TypeStr(first->rets[r])));
            for (size_t p = 0; p < matches[vi].paramtypes.size(); p++)
                if ((int)p != found &&
                    !TypeEq(matches[vi].paramtypes[p], matches[0].paramtypes[p]))
                    Error(c, cat("case functions of ", name,
                                 " disagree on non-dispatch parameter types"));
        } else {
            first = spec;
        }
        c->dispatch.push_back(spec);
        NoteOpaque();
        PropagateEffects(spec);
    }
    // As at an ordinary call, the cases' rebinds are judged where the
    // arguments leave the flow, and CalleesReturn says whether the call
    // returns.
    RestoreFlow(joined);
    reachable = argsreach;
    // A case taking a non-fixed-size variant by value gets a copy of the
    // argument, taken before the tag is read and held to the end of the call
    // on a data stack (EmitDispatch), so also across the other cases. Where
    // one of them is a call into the caller's cycle, that copy is a non-fixed
    // temporary argument of the call (§7.8 (a)).
    if (auto curspec = frames.back().spec; curspec && curspec->incycle) {
        FnSpec *into = nullptr;
        for (auto spec : c->dispatch)
            if (spec->incycle && CycleHead(spec) == CycleHead(curspec)) into = spec;
        for (size_t vi = 0; into && vi < en->variants.size(); vi++) {
            auto vt = ast.VariantTypeOf(enumtype, &en->variants[vi], c->line);
            if (matches[vi].paramtypes[found]->kind == TY_REF || !NeedsCycleStack(vt)) continue;
            Error(c, cat(FrameFnName((int)frames.size() - 1), " calls into its recursive cycle "
                         "through ", into->sf->name, " while case parameter ",
                         matches[vi].sf->params[found].name, " holds a by-value copy of "
                         "non-fixed-size ", TypeStr(vt), " (§7.8): take it by reference: ",
                         TypeStr(vt), "&"));
        }
    }
    // Like an ordinary call's, the cases' rebinds follow the argument checks.
    for (auto spec : c->dispatch) CheckCalleeRelative(c, spec, argvals);
    CalleesReturn(c->dispatch, argsreach);
    // The cases are alternatives of one call, like a match's arms: the result
    // is only as long-lived, exact and writable as every case's result. A case
    // checked without recording a root for a result only returns null there or
    // never returns, and like such an arm it does not constrain the result.
    vector<Val> results;
    vector<bool> reached;
    for (auto spec : c->dispatch) {
        CallResult(c, spec, argvals);
        results.resize(lastcallrets.size());
        reached.resize(lastcallrets.size());
        for (size_t r = 0; r < lastcallrets.size(); r++) {
            auto reaches = spec->inprogress ||
                           (r < spec->record.retroots.size() && spec->record.retroots[r].set);
            results[r] = MergeVals(results[r], reached[r], lastcallrets[r], reaches, c, true);
            reached[r] = reached[r] || reaches;
        }
    }
    lastcallrets = results;
    for (auto &mi : matches) WarnDeprecatedCall(*this, c, name, mi.sf);
    return results.empty() ? VoidVal() : results[0];
}

// A slice parameter takes a copy of the slice a reference argument points at
// (§4.1), so the argument's provenance is that slice's (SlotView), however the
// reference names the variable holding it. A reference to a grow-shrink array
// decays to a slice of elements a shrink can free, so it is no read-back of
// the slot the reference was loaded from -- that load passed the store rule
// itself -- and the view it gives faces the rule like an explicit `a[..]`
// does (§5.2).
inline void TypeCheck::LoadSliceArgs(vector<Val> &argvals, const vector<TypeExpr *> &ptypes) {
    for (size_t i = 0; i < argvals.size() && i < ptypes.size(); i++) {
        auto &av = argvals[i];
        if (!IsPlainRef(av.type)) continue;
        if (ptypes[i]->kind == TY_SLICE && av.type->ref->sub->kind == TY_SLICE) {
            av.SetProv(SlotView(av, av.type->ref->sub));
        } else if (ptypes[i]->kind == TY_SLICE &&
                   av.type->ref->sub->kind == TY_ARRAY &&
                   av.type->ref->sub->arr->akind == A_GROWSHRINK) {
            auto sub = av.type->ref->sub;
            for (auto &a : av.alts) a.slotread = a.classread = false;
            av.freshview = false;
            av.reached = sub->arr->sub;
        } else if (!IsRefOrSlice(ptypes[i]) && HoldsPlainRef(ptypes[i])) {
            auto copies = std::move(av.refcopies);
            av = DecayRef(av);
            av.refcopies = std::move(copies);
        }
    }
}

// A slice lvalue passed to a reference-to-slice parameter binds by reference
// (§4.1): the specialization and the callee's effects are keyed on the
// reference phase 2's AutoRef makes of it, rooted at the slot. What the slot
// holds as the call is made is what a view of it stands for (NoteHeld).
inline void TypeCheck::RefSliceArgs(vector<Val> &argvals, const vector<TypeExpr *> &ptypes,
                                    Line at) {
    for (size_t i = 0; i < argvals.size() && i < ptypes.size(); i++) {
        auto &av = argvals[i];
        auto pt = ptypes[i];
        if (!IsPlainRef(pt) || pt->ref->sub->kind != TY_SLICE) continue;
        if (BindsRef(av, pt)) {
            SlotRoots(av);
            av.type = ast.RefTo(ast.PlainOf(av.type), at);
            av.type->cq = !av.writable;
            av.lvalue = false;
        }
        NoteHeld(av, pt->ref->sub);
    }
}

// The slice the slot a reference to a slice names holds (Val::held): its
// slot view, but for a temporary's slot, which nothing can load again, what
// binding it by reference loaded (SlotRoots).
inline void TypeCheck::NoteHeld(Val &av, TypeExpr *slice) {
    if (av.hasheld && IsTemp(av.Root())) return;
    av.held = SlotView(av, slice);
    av.hasheld = true;
}

// A reference parameter gets a view of its contents when only parameters
// can reach its argument's storage: a slice slot's binding, or the known
// single root of an aggregate's contents. Stores through possibly aliased
// parameters join that view (NoteSlotStore). Globals and lexical storage
// the body or a callback can name have no view, nor does a recursive fn,
// whose back edges reuse its body whatever their arguments hold.
inline bool TypeCheck::HasView(Val &av, TypeExpr *pt, int reach, SFunction *sf) {
    if (sf->isrec || sf->isextern || !IsPlainRef(pt) ||
        (pt->ref->sub->kind != TY_SLICE && !HoldsPlainRef(pt->ref->sub)) ||
        av.alts.size() != 1)
        return false;
    // A path into a call's result is rooted at its temporary as the result
    // is, inexactly, but lies in it all the same.
    auto r = av.Root();
    if (!r || (!av.alts[0].exact && !IsTemp(r)) || ClassDepth(r) <= reach) return false;
    if (pt->ref->sub->kind == TY_SLICE) {
        if (r->type ? r->type->kind != TY_SLICE : !IsTemp(r) && !r->heldslice) return false;
        if (!av.hasheld) NoteHeld(av, pt->ref->sub);
    } else {
        // A whole local's stores describe every aggregate inside it. A
        // class may supply the same record through its own holder view.
        if (IsTemp(r) || (r->type ? IsRefOrSlice(r->type) : !r->heldholder)) return false;
        auto held = HeldAt(av);
        if (!held.Exact()) return false;
        av.held.TakeAlts(held);
        av.held.writable = true;
        av.held.byteview = HoldsByteView(r, pt->ref->sub);
        av.hasheld = true;
    }
    return true;
}

// Whether a back edge passing `args` keeps to what the body of `spec`, which
// is being checked, takes its parameters' classes for, as the entry call gave
// them: what points at static data still does, parameters of one class still
// point into one storage and one in a field of another's root struct into
// that field, what the body may write is writable, and no argument is a byte
// view or leads into a grow-shrink array the body does not know of. One the
// entry call passed nowhere, a null say, may point at places the body can
// name in every activation (FnRecord::given). An argument that points
// nowhere keeps to all of it: a null, or a result of the cycle's that a later
// round knows.
inline bool TypeCheck::KeepsClasses(FnSpec *spec, vector<RootArg> &args,
                                    const vector<Val> &argvals) {
    auto &key = spec->roots;
    // A global, or storage behind a parameter that the call passes on.
    auto lasting = [&](const RootAlt &a) {
        auto r = a.root;
        while (r && r->componentowner) r = r->componentowner;
        if (!r || r->isglobal) return true;
        auto passed = false;
        for (size_t i = 0; i < spec->params.size(); i++) {
            if (ParamClass(spec, i) != r) continue;
            if (!argvals[i].Exact() || argvals[i].Root() != r) return false;
            passed = true;
        }
        return passed;
    };
    for (size_t i = 0; i < args.size(); i++) {
        auto &k = key[i];
        auto &a = args[i];
        if (a.unknown) continue;
        auto isrs = IsRefOrSlice(spec->argtypes[i]);
        if ((isrs && k.writable && !a.writable) || (k.reusable && a.reusable != k.reusable) ||
            (a.byteview && !k.byteview) ||
            !std::includes(k.bytefields.begin(), k.bytefields.end(), a.bytefields.begin(),
                           a.bytefields.end()))
            return false;
        if (a.growshrink && (!k.growshrink || (k.slotread && !a.slotread) ||
                             (!k.gsvia && (a.gsvia || !TypeArgsEq(k.gselems, a.gselems)))))
            return false;
        if (k.unknown) {
            if (!isrs || !argvals[i].AsRoots().All(lasting)) return false;
            continue;
        }
        if (!k.cls && a.cls) return false;
        if (k.ownerparam >= 0 && (a.ownerparam != k.ownerparam || a.ownerfield != k.ownerfield))
            return false;
        for (size_t j = 0; k.cls && j < i; j++)
            if (key[j].cls == k.cls && !args[j].unknown && args[j].cls != a.cls) return false;
    }
    return true;
}

// ------------------------------------------------------------------
// Specialization: find or create the FnSpec for a resolved call and
// check its body (once) in call-graph order.

inline void TypeCheck::CheckDistinctParam(const SFunction *sf, size_t i, TypeExpr *pt) {
    auto &p = sf->params[i];
    if (p.isdistinct && !IsRefOrSlice(pt) && !HoldsPlainRef(pt))
        Error(p.line, cat("parameter ", p.name, " of ", sf->name,
                          " is distinct, but its type holds no reference or slice: "
                          "there is no storage to tell apart (§7.1)"));
}

// A distinct argument and every other argument must lead to separate
// storage, including through the references either of them holds (§7.1).
// Keep all alternatives here: the single root used for specialization
// bounds the argument's lifetime, not the set of places it may point.
inline void TypeCheck::CheckDistinctArgs(SFunction *sf, const vector<TypeExpr *> &types,
                                         const vector<Val> &argvals, const vector<RootArg> &roots,
                                         Node *callnode, bool after) {
    if (none_of(sf->params.begin(), sf->params.end(), [](const Param &p) { return p.isdistinct; }))
        return;
    auto n = min(types.size(), sf->params.size());
    vector<Roots> direct(n), held(n);
    for (size_t i = 0; i < n; i++) {
        auto pt = types[i];
        if (!IsRefOrSlice(pt) && !HoldsPlainRef(pt)) continue;
        direct[i] = ClassArgRoots(pt, argvals[i]);
        // A view on the argument describes the slot at entry. Its binding
        // and the contents of every holder it reaches can grow during the call.
        if (!IsRefOrSlice(pt) || HoldsPlainRef(PointeeOf(pt))) {
            auto start = direct[i];
            if (argvals[i].hasheld) start.Add(argvals[i].held);
            held[i] = ReachHeld(start, true);
        }
    }
    for (size_t i = 0; i < n; i++) {
        if (!sf->params[i].isdistinct) continue;
        for (size_t j = 0; j < n; j++) {
            if (j == i || (j < i && sf->params[j].isdistinct)) continue;
            if (ApartByType(types[i], roots[i].byteview, types[j], roots[j].byteview))
                continue;
            auto conflict = [&](const Roots &xs, const Roots &ys, bool indirect) {
                for (auto &a : xs.alts) for (auto &b : ys.alts) {
                    if (!MayAliasAlts(a, b)) continue;
                    auto name = sf->params[j].name;
                    if (after)
                        Error(callnode, cat("parameter ", sf->params[i].name, " of ", sf->name,
                                            " is distinct, but a store during this call may make it "
                                            "share storage with ", name, " (§7.1)"));
                    auto msg = cat("parameter ", sf->params[i].name, " of ", sf->name,
                                   " is distinct, but this call may hand it ");
                    if (indirect)
                        Error(callnode, cat(msg, "storage that ", name,
                                            " holds a reference or slice into (§7.1)"));
                    auto params = a.root != b.root && ClassParam(a.root) >= 0 && ClassParam(b.root) >= 0;
                    Error(callnode, cat(msg, "the storage of ", name, " too",
                                        params ? ": both arguments are parameters of the calling "
                                                 "function, and neither is distinct" : "",
                                        " (§7.1)"));
                }
            };
            conflict(direct[i], direct[j], false);
            conflict(direct[i], held[j], true);
            conflict(held[i], direct[j], false);
            conflict(held[i], held[j], true);
        }
    }
}

inline FnSpec *TypeCheck::GetOrCreateSpec(MatchInfo &mi, vector<Val> &argvals, Node *callnode) {
    auto sf = mi.sf;
    if (sf->brokensig) throw Abandoned {};
    // A thread_fn starts a program of its own (§11.2), whose one
    // specialization a spawn makes (EnsureThreadSpec): no call runs it,
    // however it names it -- as a member, through a function value, as a
    // dispatched case or as a format overload.
    if (sf->isthread)
        Error(callnode, cat("thread_fn ", sf->name, " is spawned with thread_spawn, not called"));
    // A nested function is specialized where it is declared (§7.5). A call
    // that reaches the declaration ahead of the declaring body (a nested
    // function declared earlier calling it) would have it name variables
    // not bound yet.
    if (sf->isnested && LexFrame(mi.env, sf) >= 0 && !declsiteof.count({ mi.env, sf }))
        Error(callnode, cat(sf->name, " (declared at ", Where(sf->line),
                            ") is called before its declaration is reached (§7.5)"));
    auto narrowedenv = NarrowedOptionals(mi);
    // Root classes: distinct roots of ref/slice args ordered by depth.
    vector<RootArg> roots(mi.paramtypes.size());
    vector<RootArg> views(mi.paramtypes.size());
    for (auto &va : views) va.cls = -1;
    vector<VarDef *> argroots(mi.paramtypes.size(), nullptr);
    vector<VarDef *> distinct;
    // The entries given a class so far, each with the root it was given for.
    vector<pair<RootArg *, VarDef *>> members;
    auto classify = [&](RootArg &ra, VarDef *r) {
        // Only bounded, by the globals: a byte view may be of any of them,
        // whatever its type says, so in the body it is no static data.
        if (!r && ra.byteview && !ra.exact && !ra.unknown) r = AnyGlobal();
        if (!r) {
            ra.cls = 0;
            return;
        }
        auto idx = -1;
        // Sharing a class says the two arguments point into the same
        // storage, which an inexactly rooted one does not establish: it
        // names a scope its pointee outlives, not the storage that
        // owns it (§9.5). Such an argument gets a class to itself, one
        // an exact argument with the same root does not join either, so
        // a class is always one root's storage whatever the call site.
        // Which arrays in it the arguments lie in, the class does not say
        // (RootArg::onearray).
        if (ra.exact)
            for (auto [m, mr] : members)
                if (mr == r && m->exact) idx = m->cls - 1;
        if (idx < 0) {
            // Keep distinct ordered by the depths the classes take in
            // the body, so classes mean outlives-rank there.
            auto ins = distinct.size();
            while (ins > 0 && ClassDepth(distinct[ins - 1]) > ClassDepth(r)) ins--;
            distinct.insert(distinct.begin() + ins, r);
            for (auto [m, mr] : members) if (m->cls > (int)ins) m->cls++;
            idx = (int)ins;
        }
        ra.cls = idx + 1;
        members.push_back({ &ra, r });
    };
    for (size_t i = 0; i < mi.paramtypes.size(); i++) {
        auto pt = mi.paramtypes[i];
        auto isrs = IsRefOrSlice(pt);
        // A by-value parameter holding references (§9.2's holder values)
        // is keyed by the root bounding its contents, as the spec's
        // "implicitly generic over those fields' roots" says.
        auto holder = !isrs && HoldsPlainRef(pt);
        if (!isrs && !holder) continue;
        // The class stands for every place the argument may point; the
        // innermost of them is where it stands in the body.
        const Roots &ar = holder ? ContentsOf(argvals[i]) : argvals[i].AsRoots();
        auto r = ar.Root();
        argroots[i] = r;
        auto &ra = roots[i];
        // A reference that points nowhere yet, or a holder whose contents
        // do (Roots::unknown): no class.
        ra.unknown = isrs ? ar.None() : ar.Unknown();
        // A `const` parameter is read-only whatever the argument (§9.5).
        ra.writable = argvals[i].writable && !pt->cq;
        // A holder passed by value is a copy: what the callee writes through
        // the references in it is NoteHeldArgs'.
        if (ra.writable && isrs) NoteWrite(argvals[i], argvals[i].basevar);
        // A pool reference only where the parameter can carry the freelist (§5.4).
        ra.reusable = CarriesPool(pt) ? argvals[i].reusable : 0;
        ra.exact = ar.Exact();
        ra.heldexact = holder && ra.exact && !sf->isrec;
        // Any root the argument may have that holds a grow-shrink array, or
        // for a reference to a slice one that slice may point into. A root
        // that only bounds a reference or slice argument stands for what it
        // leads to as well: a grow-shrink array there the argument may point
        // into (GrowShrinkTaint), or one its pointee holds, which the body
        // reaches through the parameter. A reference or slice whose pointee
        // can neither lie in such an array's elements nor hold one has
        // nothing to do with it (a `u8[>..]&` beside a `u8[>..<]` tail).
        auto pointee = isrs ? PointeeOf(pt) : nullptr;
        auto gsroot = ar.Any([&](const RootAlt &a) {
            if (!IsGrowShrinkRoot(a.root)) return false;
            if (!pointee || argvals[i].byteview || ContainsGrowShrink(pointee)) return true;
            return GrowShrinkCanHold(a.root, pointee) ||
                   (!a.exact && BoundReachesGrowShrink(a.root, pointee, false));
        });
        auto gspointee = isrs && ar.Any([&](const RootAlt &a) {
            return !a.exact && ContainsGrowShrink(PointeeOf(pt));
        });
        ra.growshrink = gsroot || gspointee || (isrs && GrowShrinkTaint(argvals[i], pt));
        ra.gsvia = ra.growshrink && !(ar.Exact() && IsGrowShrinkRoot(r));
        // Where the array is the root's own, what its elements can be: a
        // class passed on names the same array its root named.
        if (ra.growshrink && !ra.gsvia) {
            if (r->type) GrowShrinkElems(r->type, ra.gselems);
            else ra.gselems = r->gselems;
            ra.gsvia = ra.gselems.empty();
        }
        // A callee may return a subview of a slice argument. Keep its
        // slot-read proof even when the root is not known to reach a
        // grow-shrink array, so the returned slice keeps it at the call.
        ra.slotread = (gsroot || gspointee || pt->kind == TY_SLICE) && ar.AllSlotRead();
        // A reference to a slice names the slot holding it: the class is a
        // byte view where a slice variable it names holds one.
        ra.byteview = argvals[i].byteview ||
                      (pt->kind == TY_REF && pt->ref->sub->kind == TY_SLICE &&
                       ar.Any([&](const RootAlt &a) {
                           return ByteViewIn(a.root) || (IsBoundVar(a.root) && a.root->ref.byteview);
                       }));
        // A view may have been stored since the reference was bound, also
        // where the reference is in a holder passed by value.
        if (hasbyteviews && !ra.unknown && (holder || HoldsPlainRef(pointee))) {
            ra.byteview = ra.byteview || LeadsToByteView(ar, holder ? pt : pointee);
            auto si = ra.byteview && pt->kind == TY_REF && pointee->kind == TY_STRUCT
                          ? GetStructInst(pointee) : nullptr;
            for (size_t f = 0; si && si->st->isroot && f < si->ftypes.size(); f++) {
                auto ft = si->ftypes[f];
                if (ft && ReachesU8(ft) && LeadsToByteView(ProjectRoots(ar, pointee, (int)f), ft))
                    ra.bytefields.push_back((int)f);
            }
        }
        if (ra.exact) ra.pool = PoolOf(r);
        classify(ra, r);
    }
    // Preserve an owner's relationship to a separately supplied component.
    // This is a storage path, not a uniqueness assumption about the owner type.
    for (size_t i = 0; i < roots.size(); i++) {
        auto r = argroots[i];
        if (!r || !r->componentowner || !roots[i].exact) continue;
        for (size_t j = 0; j < roots.size(); j++) {
            auto pt = mi.paramtypes[j];
            // A holder's class owns the fields of every root struct its
            // references lead to, whichever types those are.
            if (!roots[j].exact || argroots[j] != r->componentowner ||
                pt->kind != TY_REF || !TypeEq(ast.PlainOf(pt->ref->sub), r->componentbase))
                continue;
            roots[i].ownerparam = (int)j;
            roots[i].ownerfield = r->componentfield;
            break;
        }
    }
    // The contents of an argument only the callee's parameters reach get
    // a class of their own, which a load through that parameter sees.
    auto reach = EnvReach(mi);
    for (size_t i = 0; i < mi.paramtypes.size(); i++) {
        auto pt = mi.paramtypes[i];
        if (!HasView(argvals[i], pt, reach, sf)) continue;
        auto &hp = argvals[i].held;
        auto hr = hp.Root();
        auto &va = views[i];
        va.unknown = hp.None();
        va.writable = hp.writable && !pt->ref->sub->cq;
        va.reusable = CarriesPool(pt->ref->sub) ? hp.reusable : 0;
        va.exact = hp.Exact();
        va.heldexact = pt->ref->sub->kind != TY_SLICE && hp.Exact();
        auto contents = pt->ref->sub;
        auto gsroot = hp.Any([&](const RootAlt &a) { return IsGrowShrinkRoot(a.root); });
        auto holder = contents->kind != TY_SLICE;
        auto gspointee = !holder && hp.Any([&](const RootAlt &a) {
            return !a.exact && ContainsGrowShrink(PointeeOf(contents));
        });
        va.growshrink = gsroot || gspointee || (!holder && GrowShrinkTaint(hp, contents));
        va.gsvia = va.growshrink && !(hp.Exact() && IsGrowShrinkRoot(hr));
        if (va.growshrink && !va.gsvia) {
            if (hr->type) GrowShrinkElems(hr->type, va.gselems);
            else va.gselems = hr->gselems;
            va.gsvia = va.gselems.empty();
        }
        va.slotread = (gsroot || gspointee) && hp.AllSlotRead();
        va.byteview = hp.byteview;
        if (va.exact) va.pool = PoolOf(hr);
        classify(va, hr);
    }
    CheckDistinctArgs(sf, mi.paramtypes, argvals, roots, callnode, false);
    // The element types a class's parameters reach arrays of that its storage
    // holds only as one array's elements (RootArg::onearray); a class passed
    // on knows that only of what its own key fixed (OneArrayOf).
    for (size_t i = 0; i < roots.size(); i++) {
        auto &ra = roots[i];
        if (ra.cls <= 0 || !ra.exact) continue;
        vector<TypeExpr *> elems;
        for (size_t j = 0; j < roots.size(); j++)
            if (roots[j].cls == ra.cls) AppendArrayElemsReached(mi.paramtypes[j], elems);
        for (auto e : elems)
            if (OneArrayOf(argroots[i], e)) ra.onearray.push_back(e);
    }
    // Class numbers alone cannot tell equal depths from a strict order, or a
    // global from a local, and a body that sees a lexical environment
    // compares its classes with that environment's variables too; the
    // depth keys say all of that (RootArg::depthkey). An extern function's
    // body is C, which compares none.
    vector<int> depthkeys(distinct.size());
    for (size_t k = 0, rank = 0; k < distinct.size() && !sf->isextern; k++) {
        auto d = ClassDepth(distinct[k]);
        if (d <= reach) {
            depthkeys[k] = d;
            continue;
        }
        if (k == 0 || ClassDepth(distinct[k - 1]) != d) rank++;
        depthkeys[k] = -(int)rank;
    }
    for (auto [ra, r] : members) {
        ra->depth = ClassDepth(distinct[ra->cls - 1]);
        ra->depthkey = depthkeys[ra->cls - 1];
    }
    // A class of a parameter names whatever that parameter does, so it is as
    // concrete as the parameter (`via`, settled after checking), provided
    // nothing beside it here can be the same array. The classes must all be
    // parameters of one specialization P: this call is in P's body, in a
    // function nested in P, or in a function value written in P, and all of
    // them see the classes of one activation of P. A variable of P or of a
    // function nested in P lives inside that activation, so it is a different
    // array from each of them; a global, a variable of P's lexical ancestors,
    // another synthetic root or a class of a second specialization may be the
    // same array as one of them.
    vector<pair<FnSpec *, int>> classes(roots.size(), { nullptr, -1 });
    for (size_t i = 0; i < roots.size(); i++)
        for (auto fi = (int)frames.size() - 1; argroots[i] && !classes[i].first && fi >= 0; fi--)
            for (size_t j = 0; frames[fi].spec && j < frames[fi].spec->params.size(); j++)
                if (ProjectedFrom(argroots[i], frames[fi].spec->params[j]->ref.Root())) {
                    classes[i] = { frames[fi].spec, (int)j };
                    break;
                }
    auto within = [](FnSpec *s, FnSpec *p) {
        for (; s; s = s->lexparent) if (s == p) return true;
        return false;
    };
    // Whether argument i brings a reference to a growable array, itself or in
    // a holder, whose class stands for that array too.
    auto fat = [&](size_t i) {
        if (!argroots[i]) return false;
        vector<TypeExpr *> pointees;
        RefPointees(mi.paramtypes[i], pointees);
        return any_of(pointees.begin(), pointees.end(), [&](TypeExpr *t) {
            return ClassOf(t) == SC_RESIZABLE || ClassOf(t) == SC_ROOT;
        });
    };
    FnSpec *owner = nullptr;
    auto external = false;
    for (size_t i = 0; i < roots.size(); i++) {
        if (!fat(i) || !classes[i].first) continue;
        external = external || (owner && classes[i].first != owner);
        owner = classes[i].first;
    }
    for (size_t i = 0; i < roots.size(); i++) {
        auto r = argroots[i];
        if (owner && fat(i) && !classes[i].first && !(r->ownerspec && within(r->ownerspec, owner)))
            external = true;
    }
    for (size_t i = 0; i < roots.size(); i++) {
        auto r = argroots[i];
        if (!r) continue;
        if (classes[i].first) {
            roots[i].concrete = !external;
            roots[i].via.push_back(classes[i]);
        } else {
            roots[i].concrete = (r->isglobal || r->ownerspec) &&
                                (!owner || (!external && r->ownerspec && within(r->ownerspec, owner)));
        }
    }
    // What the arguments are for FnSpec::openargs, made for the first
    // specialization that has those and again once a join may have added to
    // what one holds (EnvUnchanged).
    vector<OpenArg> openargs;
    auto sameopenargs = [&](const FnSpec *spec) {
        if (spec->openargs.empty()) return true;
        if (openargs.empty()) openargs = OpenArgsOf(argvals);
        return openargs == spec->openargs;
    };
    set<VarDef *> joined;
    auto envunchanged = [&](const FnSpec *spec) {
        auto n = joined.size();
        auto same = EnvUnchanged(spec, joined);
        if (joined.size() != n) openargs.clear();
        return same;
    };
    for (auto spec : SpecsOf(sf)) {
        // A reuse would merge an exemplar's call into what the real calls
        // agreed on (CheckExemplars).
        if (spec->id < exemplarbase) continue;
        // A frame's layout check was made before the frame had its fields.
        if (spec->layoutcheck) continue;
        if (spec->lexparent != mi.env) continue;
        if (!spec->inprogress && spec->narrowedenv != narrowedenv) continue;
        // A cycle's member due for its next round is checked again below
        // with what it reads then. A failed one read what it read before
        // its check was cut short, which decides nothing.
        if (!spec->inprogress && !spec->stale && !spec->failed &&
            (spec->storesout || !sameopenargs(spec) || !envunchanged(spec)))
            continue;
        // One the last round of its cycle did not reach has no record that
        // settled (CheckSpecBody): a call after the cycle is checked anew.
        if (spec->stale && !CycleHead(spec)->inprogress) continue;
        if (!TypeArgsEq(spec->argtypes, mi.paramtypes)) continue;
        // A type argument no parameter type mentions (`size<u8>()`) shows
        // only in the bindings.
        if (!BindingsEq(spec->bindings, mi.bindings)) continue;
        if (spec->litparams != mi.litparams) continue;
        if (spec->fnvals.size() != mi.fnvals.size()) continue;
        auto fvok = true;
        for (size_t i = 0; i < mi.fnvals.size(); i++)
            fvok &= spec->fnvals[i].second == mi.fnvals[i].second;
        if (!fvok) continue;
        auto rootsok = spec->roots == roots && spec->views == views;
        for (size_t i = 0; rootsok && i < roots.size(); i++)
            rootsok = TypeArgsEq(spec->roots[i].gselems, roots[i].gselems) &&
                      TypeArgsEq(spec->views[i].gselems, views[i].gselems) &&
                      TypeArgsEq(spec->roots[i].onearray, roots[i].onearray);
        // Even a back edge passes only arrays whose element types its body
        // may take a reference to be an element of (§3.3), so one whose
        // classes say that of fewer types is checked as a call of its own.
        auto onearrayok = true;
        for (size_t i = 0; i < roots.size() && i < spec->roots.size(); i++)
            for (auto e : spec->roots[i].onearray) {
                auto has = false;
                for (auto f : roots[i].onearray) has = has || TypeEq(e, f);
                onearrayok = onearrayok && has;
            }
        if (!onearrayok) continue;
        // Nor may it break what the body takes its classes for.
        if (spec->inprogress && !rootsok && !KeepsClasses(spec, roots, argvals)) continue;
        auto depthsok = rootsok;
        for (size_t i = 0; depthsok && i < roots.size(); i++)
            depthsok = spec->roots[i].depthkey == roots[i].depthkey &&
                       spec->views[i].depthkey == views[i].depthkey;
        // A back edge reuses the in-progress spec whatever else its roots
        // are (§7.8): inside a cycle, references rooted at cycle locals may
        // not be stored or returned, so their identity is irrelevant, and
        // the pool parameters that may be stored are checked below to be
        // the same ones the entry call passed.
        if (!depthsok && !spec->inprogress) continue;
        // A long-distance return was checked against a concrete enclosing
        // specialization. Reusing this body under another one would keep
        // its old return types and roots, even when its own arguments are
        // identical (a parameterless helper returning a literal, for example).
        auto needsok = true;
        for (auto &need : spec->neednames) {
            for (auto i = (int)frames.size() - 1; i >= 0; i--) {
                if (frames[i].isfunval || !need.Names(frames[i].sf)) continue;
                needsok &= frames[i].spec == need.target;
                break;
            }
        }
        if (!needsok && !spec->inprogress) continue;
        // The call would reuse a specialization whose check the error of
        // another root cut short (FnSpec::failed): what that error reported
        // stands for this call too, and this root ends here, silently.
        if (spec->failed) throw Abandoned {};
        // Exactness and concreteness are not part of the key, so what the
        // specialization records is what every call site that reaches it
        // agrees on. A back edge with other classes than the key's passes
        // arrays the key's classes do not describe.
        for (size_t i = 0; i < roots.size() && i < spec->roots.size(); i++) {
            auto &sr = spec->roots[i];
            sr.exact = sr.exact && roots[i].exact;
            sr.concrete = sr.concrete && roots[i].concrete && rootsok;
            for (auto &v : roots[i].via)
                if (find(sr.via.begin(), sr.via.end(), v) == sr.via.end()) sr.via.push_back(v);
            if (rootsok) spec->views[i].exact = spec->views[i].exact && views[i].exact;
        }
        if (spec->inprogress) {
            for (auto v : spec->narrowedenv)
                if (!v->narrowed)
                    Error(callnode, cat("recursive call requires optional ", v->name,
                                        " to remain narrowed (§3.8)"));
            ValidateCycle(spec, callnode);
            auto &given = spec->record.given;
            for (size_t i = 0; i < roots.size(); i++) {
                if (!spec->roots[i].unknown || roots[i].unknown) continue;
                given.resize(roots.size());
                for (auto a : argvals[i].alts) {
                    a.from = nullptr;
                    a.slotread = a.classread = false;
                    given[i].Add(a);
                }
            }
            ValidatePoolArgs(spec, argvals, callnode);
            ValidateThreadArgs(spec, argvals, callnode);
        } else if (CycleHead(spec)->inprogress) {
            // A finished member of a cycle still being checked leads back
            // into it, as a back edge does.
            JoinCycle(spec, callnode);
            ValidateThreadArgs(spec, argvals, callnode);
        }
        vector<pair<SFunction *, FnSpec *>> path;
        for (auto &f : frames) path.push_back({ f.isfunval ? nullptr : f.sf, f.spec });
        spec->neededges.push_back({ callnode, std::move(path) });
        ValidateNeeds(spec, callnode);
        NoteLitArgs(spec, argvals, callnode);
        // A member of a cycle whose next round has yet to check it again.
        if (spec->stale) {
            spec->stale = false;
            CheckSpecBodyOnce(spec, &argvals, callnode->line, Is<Call>(callnode));
        } else if (!spec->inprogress) {
            ReplayOuterExits(spec);
            ReplayEnvExits(spec);
        }
        NoteCalleeEnvReads(spec);
        NoteHeldArgs(spec, argvals, callnode);
        return spec;
    }
    // The specializations in progress are the ones this call path is
    // checking, each nested in the one before.
    auto nested = 0;
    for (auto s : SpecsOf(sf)) nested += s->inprogress;
    if (nested >= MAXNESTEDSPECS) {
        string inst;
        DumpInstance(ast, inst, sf, mi.paramtypes, mi.litparams, mi.bindings, mi.fnvals);
        Error(callnode, cat("instantiating ", inst, " would put more than ", MAXNESTEDSPECS,
                            " specializations of ", sf->qname, " in progress on this call path: "
                            "a recursive call must reach a finite set of instantiations (§7.8)"));
    }
    auto spec = ast.NewFnSpec();
    spec->sf = sf;
    spec->lexparent = mi.env;
    spec->narrowedenv = narrowedenv;
    spec->argtypes = mi.paramtypes;
    spec->roots = roots;
    spec->views = views;
    spec->litparams = mi.litparams;
    spec->fnvals = mi.fnvals;
    spec->bindings = mi.bindings;
    // An error in what the call's literal arguments rely on is the call
    // site's: it leaves no specialization behind for a later call to reuse.
    NoteLitArgs(spec, argvals, callnode);
    SpecsOf(sf).push_back(spec);
    CheckSpecBody(spec, &argvals, callnode->line, Is<Call>(callnode));
    NoteCalleeEnvReads(spec);
    NoteHeldArgs(spec, argvals, callnode);
    return spec;
}

// Only the callee's lexical environment is shared; ordinary caller locals
// are separate from a non-nested function. Globals are always shared.
inline vector<VarDef *> TypeCheck::NarrowedOptionals(const MatchInfo &mi) {
    vector<VarDef *> out;
    set<VarDef *> seenvars;
    set<FnSpec *> seenenvs;
    auto optional = [](VarDef *v) {
        return v->narrowed && v->type && (IsOptional(v->type) || IsIndexOpt(v->type));
    };
    auto add = [&](VarDef *v) {
        if (optional(v) && seenvars.insert(v).second) out.push_back(v);
    };
    for (auto v : narrowedglobals) add(v);
    // A function value reaches the environment it was written in, whichever
    // function it is handed to; fi is that environment's frame (LexFrame).
    function<void(FnSpec *, int)> addenv = [&](FnSpec *e, int fi) {
        if (e && !seenenvs.insert(e).second) return;
        for (; fi >= 0; fi = frames[fi].lexframe) {
            auto end = fi + 1 < (int)frames.size() ? frames[fi + 1].varbase : (int)vars.size();
            for (auto i = frames[fi].varbase; i < end; i++) add(vars[i]);
        }
        for (auto sp = e; sp; sp = sp->lexparent)
            for (auto &fv : sp->fnvals) addenv(fv.second.env, LexFrame(fv.second));
    };
    addenv(mi.env, LexFrame(mi.env, mi.sf));
    for (auto &fv : mi.fnvals) addenv(fv.second.env, LexFrame(fv.second));
    return out;
}

inline EnvRead TypeCheck::EnvReadOf(VarDef *vd) {
    return { vd, vd->assigned, vd->maybeassigned, vd->lin, vd->refrootknown, vd->ref,
             vd->contents, vd->contentbyteview, vd->slotref };
}

// A body names vd outside its activation: a nested function one of its
// lexical parents' variables, a function value's body one of the frame it
// was written in, a global initializer's (no ownerspec) among them. Named
// first, vd is as the body's check began with it, or a callee named it
// first and took it over as that (NoteCalleeEnvReads); what the body then
// does to it follows from that.
inline void TypeCheck::NoteEnvRead(VarDef *vd) {
    JoinOpenStores(vd);
    auto spec = CurRealFrame().spec;
    if (!spec || vd->isglobal || vd->ownerspec == spec) return;
    for (auto &r : spec->envreads) if (r.var == vd) return;
    spec->envreads.push_back(EnvReadOf(vd));
}

// The caller's check stands on what the callee's did outside its activation,
// where that lies outside the caller's activation too. The callee finds such
// a variable as the caller's check began with it, unless the caller named it
// before, which it then has on record.
inline void TypeCheck::NoteCalleeEnvReads(FnSpec *callee) {
    auto spec = CurRealFrame().spec;
    if (!spec || spec == callee) return;
    for (auto &r : callee->envreads) {
        if (r.var->ownerspec == spec) continue;
        auto known = false;
        for (auto &s : spec->envreads) known = known || s.var == r.var;
        if (!known) spec->envreads.push_back(r);
    }
}

// Whether vd is as r found it: the same roots, the same contents, assigned
// or not as it was, a slot a reference has been made to or not
// (StoreIntoSlot), and for a `let`, which is assigned only where it cannot
// be already (§4.4), maybe assigned or not as it was.
inline bool TypeCheck::EnvIs(const VarDef *vd, const EnvRead &r) {
    return vd->assigned == r.assigned && (!vd->linear || vd->lin == r.lin) &&
           (vd->isvar || vd->maybeassigned == r.maybeassigned) &&
           vd->refrootknown == r.refrootknown &&
           vd->ref == r.ref && vd->contents == r.contents &&
           vd->contentbyteview == r.contentbyteview && vd->slotref == r.slotref;
}

// Whether each variable the body read outside its activation is as it was
// then, so its check stands for a call now. What the calls open around this
// one have stored there by now counts, as it does where the body reads it:
// `joined` are the variables whose records have those already.
inline bool TypeCheck::EnvUnchanged(const FnSpec *spec, set<VarDef *> &joined) {
    for (auto &r : spec->envreads) {
        if (joined.insert(r.var).second) JoinOpenStores(r.var);
        if (!EnvIs(r.var, r)) return false;
    }
    return true;
}

// Where a body's check left the variables outside its activation that it
// read, recorded after each check. A cycle's last round changes none of
// them (CycleRound), so the ones its members take over from each other
// once it has settled (ShareCycleEnvReads) are left as they were found.
inline void TypeCheck::RecordEnvExits(FnSpec *spec) {
    spec->envexits.clear();
    for (auto &r : spec->envreads) spec->envexits.push_back(EnvReadOf(r.var));
}

// A call reusing a body finds the variables outside its activation as its
// check began with them (EnvUnchanged), and leaves them as the check did:
// rebound, assigned, holding what the body stored. That is not how they
// already are where their declaration was checked again since -- in a
// loop's next pass, a cycle's next round -- or where the flow of another
// branch dropped an assignment.
inline void TypeCheck::ReplayEnvExits(FnSpec *spec) {
    for (auto &x : spec->envexits) {
        auto v = x.var;
        // Whether it is assigned is flow, which a loop's passes compare at
        // its head (SameFlow), not a fact fed back. A `var` is not keyed by
        // whether it may be assigned (EnvIs), and stays so where it was.
        v->assigned = x.assigned;
        v->maybeassigned = v->maybeassigned || x.maybeassigned;
        // What it holds of a linear value is flow as well.
        if (v->linear) v->lin = x.lin;
        if (EnvIs(v, x)) continue;
        v->refrootknown = x.refrootknown;
        v->ref = x.ref;
        v->contents = x.contents;
        if (x.contentbyteview) NoteByteViewIn(v);
        v->slotref = v->slotref || x.slotref;
        NoteFact(v);
    }
}

// An exit of the body that frame tf checks, reached here: its caller finds a
// variable outside it assigned where every exit does, and maybe assigned
// where any may be (§4.4). `added`: those a reused callee's activation had
// assigned when it took the exit, where they were unassigned when it began,
// and those it may have assigned, where none could be (FnSpec::outerexits).
// The exit leaves the bodies checked in the frames above tf too, each of
// which records what it had assigned by then for a call reusing it.
inline void TypeCheck::NoteExit(int tf, const OuterExit *added) {
    auto e = frames[tf].exits;
    if (!reachable || !e) return;
    auto isassigned = [&](VarDef *v) {
        return v->assigned || (added && added->assigned.count(v));
    };
    auto maybe = [&](VarDef *v) {
        return v->maybeassigned || (added && added->maybeassigned.count(v));
    };
    for (size_t i = 0; i < e->vars.size(); i++) {
        e->assigned[i] = (!e->reached || e->assigned[i]) && isassigned(e->vars[i]);
        e->maybeassigned[i] = (e->reached && e->maybeassigned[i]) || maybe(e->vars[i]);
    }
    // What the exit leaves of the linear variables outside the body: as they
    // are here, or as the reused callee's check found them when it took it.
    auto linearat = [&](VarDef *v) {
        if (added)
            for (auto &[w, f] : added->lin) if (w == v) return f;
        return v->lin;
    };
    for (size_t i = 0; i < e->linearvars.size(); i++) {
        auto here = linearat(e->linearvars[i]);
        e->lin[i] = e->reached ? JoinLinear(e->lin[i], here) : here;
    }
    e->reached = true;
    auto target = frames[tf].spec;
    for (auto k = tf + 1; k < (int)frames.size(); k++) {
        auto mine = frames[k].exits;
        if (!mine) continue;
        OuterExit x { target };
        for (auto v : e->linearvars) x.lin.push_back({ v, linearat(v) });
        for (auto v : e->vars) {
            auto at = find(mine->vars.begin(), mine->vars.end(), v);
            if (at == mine->vars.end()) continue;
            if (isassigned(v)) x.assigned.insert(v);
            if (maybe(v) && !mine->maybeonentry[at - mine->vars.begin()])
                x.maybeassigned.insert(v);
        }
        auto &outer = frames[k].spec->outerexits;
        auto known = false;
        for (auto &o : outer) {
            if (o.target != target) continue;
            // What every exit of the target it takes has assigned, and what
            // any of them may have.
            std::erase_if(o.assigned, [&](VarDef *v) { return !x.assigned.count(v); });
            o.maybeassigned.insert(x.maybeassigned.begin(), x.maybeassigned.end());
            for (auto &[v, f] : x.lin) {
                auto seen = false;
                for (auto &[w, g] : o.lin)
                    if (w == v) {
                        g = JoinLinear(g, f);
                        seen = true;
                    }
                if (!seen) o.lin.push_back({ v, f });
            }
            known = true;
        }
        if (!known) outer.push_back(std::move(x));
    }
}

// A call reusing a body takes the exits of the bodies outside it that its
// check took, having assigned what the check had by each, and maybe what it
// may have by any. Their targets are on the call path, the body being reused
// only under the specializations its long-distance returns were checked
// against (FnSpec::needs).
inline void TypeCheck::ReplayOuterExits(FnSpec *spec) {
    for (auto &x : spec->outerexits) {
        for (auto i = (int)frames.size() - 1; i >= 0; i--) {
            if (frames[i].isfunval || frames[i].spec != x.target) continue;
            NoteExit(i, &x);
            break;
        }
    }
}

// A cycle's members read each other's records at their back edges, so each
// member's check stands on what any of them read outside the cycle.
inline void TypeCheck::ShareCycleEnvReads(FnSpec *head) {
    auto &members = head->cyclemembers;
    vector<EnvRead> all;
    auto add = [](vector<EnvRead> &to, const EnvRead &r) {
        for (auto &s : to) if (s.var == r.var) return;
        to.push_back(r);
    };
    for (auto m : members)
        for (auto &r : m->envreads)
            if (find(members.begin(), members.end(), r.var->ownerspec) == members.end())
                add(all, r);
    for (auto m : members)
        for (auto &r : all) add(m->envreads, r);
}

inline void TypeCheck::ApplyCalleeRebinds(FnSpec *spec) {
    // The record read: none in a cycle's first round (RecordOf), whose back
    // edge rebinds nothing yet.
    auto rec = RecordOf(spec);
    if (!rec) return;
    auto caller = CurRealFrame().spec;
    for (auto v : rec->reboundoptionals) {
        KillNarrow(v);
        if (caller && v->ownerspec != caller) caller->record.reboundoptionals.insert(v);
    }
}

// A literal parameter's adaptation to a type (§7.7), recorded on the
// specialization that owns the parameter.
inline void TypeCheck::RecordLitAdapt(const Val &v, TypeExpr *t, Line at) {
    if (!litrecord || !v.unsizedparam) return;
    auto vd = v.unsizedparam;
    auto spec = vd->ownerspec;
    if (!spec) return;
    for (size_t i = 0; i < spec->params.size(); i++) {
        if (spec->params[i] != vd) continue;
        for (auto &la : spec->litadapts)
            if (la.param == (int)i && TypeEq(la.type, t)) return;
        spec->litadapts.push_back(LitAdapt { (int)i, t, at });
    }
}

// The literal arguments of a call: a literal is checked against the
// parameter's adaptations once the program is checked; a literal
// parameter passed on adds the callee's adaptations to its own.
inline void TypeCheck::NoteLitArgs(FnSpec *spec, vector<Val> &argvals, Node *at) {
    for (auto li : spec->litparams) {
        if (li >= (int)argvals.size()) continue;
        auto &av = argvals[li];
        if (av.ck != CK_NONE) {
            RelyOnNamed(av, at);
            litchecks.push_back(LitCheck { spec, li, av, at });
        } else if (av.unsized && av.unsizedparam && av.unsizedparam->ownerspec) {
            auto from = av.unsizedparam->ownerspec;
            for (size_t i = 0; i < from->params.size(); i++)
                if (from->params[i] == av.unsizedparam)
                    from->litflows.push_back(LitFlow { (int)i, spec, li });
        }
    }
}

inline void TypeCheck::VerifyLiterals() {
    for (auto &lc : litchecks) CheckItem([&] {
        set<pair<FnSpec *, int>> seen;
        vector<pair<FnSpec *, int>> todo { { lc.spec, lc.param } };
        while (!todo.empty()) {
            auto [spec, param] = todo.back();
            todo.pop_back();
            if (!seen.insert({ spec, param }).second) continue;
            for (auto &la : spec->litadapts) {
                if (la.param != param || la.type->kind != TY_INT || lc.lit.ck != CK_INT) continue;
                if (FitsIntStorage(lc.lit.ival, lc.lit.uns, la.type->intstorage)) continue;
                Error(lc.at, cat("argument ", (int64_t)lc.param + 1, " of ", lc.spec->sf->name,
                                 ": constant ", ConstStr(lc.lit), " does not fit ",
                                 TypeStr(la.type), ", which parameter ",
                                 spec->sf->params[param].name, " takes at ", Where(la.at),
                                 " (§7.7)"));
            }
            for (auto &lf : spec->litflows)
                if (lf.param == param) todo.push_back({ lf.to, lf.toparam });
        }
    });
}

inline void TypeCheck::ValidateCycle(FnSpec *spec, Node *callnode) {
    if (!spec->sf->isrec)
        Error(callnode, cat("recursive call cycle through ", spec->sf->name,
                            ", which is not declared `recursive fn` (§7.8)"));
    auto fi = FrameOfSpec(spec);
    if (fi < 0) fi = 0;
    for (auto i = fi; i < (int)frames.size(); i++) {
        if (!frames[i].spec || !frames[i].sf || frames[i].isfunval) continue;
        for (auto &p : frames[i].sf->params)
            if (!p.type)
                Error(callnode, cat("function ", frames[i].sf->name, " is in a recursive "
                                    "cycle and needs fully explicit parameter types"));
    }
    JoinCycle(spec, callnode);
    // A cycle function without an explicit return type is committed to
    // returning nothing at the back edge; a later `return v` then errors
    // with a mismatch (return-type inference cannot cross the back edge).
    spec->retsknown = true;
}

inline FnSpec *TypeCheck::CycleHead(FnSpec *s) {
    while (s->cyclelink) s = s->cyclelink;
    return s;
}

// A call into the recursive cycle spec belongs to (§7.8): a back edge, or a
// call reaching a finished member of a cycle whose outermost member is still
// in progress. Every frame from that member inward is inside a call into the
// cycle, or is making this one, so it joins the cycle. A non-fixed-size
// variable any of them has in scope keeps its data stack across that call,
// which would take a stack per activation: an error at the frame's call,
// unless the stack is the one the function's result goes to (HoldLocal).
inline void TypeCheck::JoinCycle(FnSpec *spec, Node *callnode) {
    auto head = CycleHead(spec);
    auto fi = FrameOfSpec(head);
    if (fi < 0) fi = 0;
    auto last = (int)frames.size() - 1;
    for (auto i = fi; i <= last; i++) {
        auto &f = frames[i];
        // The frame's call into the cycle is the one the next frame checks;
        // a field default's frame records none, and is part of the call
        // below it.
        f.cyclecall = callnode->line;
        for (auto j = i + 1; j <= last; j++)
            if (frames[j].callline.line > 0) { f.cyclecall = frames[j].callline; break; }
        f.cyclecalls++;
        if (!f.spec || !f.sf || f.isfunval) continue;
        f.spec->incycle = true;
        // Cycles that meet are one: the head's members are checked in its
        // rounds (CheckSpecBody).
        if (auto h = CycleHead(f.spec); h != head) {
            h->cyclelink = head;
            for (auto m : h->cyclemembers) head->cyclemembers.push_back(m);
            h->cyclemembers.clear();
        }
        auto &members = head->cyclemembers;
        if (find(members.begin(), members.end(), f.spec) == members.end())
            members.push_back(f.spec);
        if (!f.spec->joinedat.line) f.spec->joinedat = f.cyclecall;
        NoInferredRefResult(f.spec, f.cyclecall);
    }
    for (auto i = fi; i <= last; i++) {
        auto end = i < last ? frames[i + 1].varbase : (int)vars.size();
        for (auto vi = frames[i].varbase; vi < end; vi++) {
            auto v = vars[vi];
            if (!v->type || !NeedsCycleStack(v->type)) continue;
            if (v->isparam)
                Error(frames[i].cyclecall,
                      cat(FrameFnName(i), " calls into its recursive cycle while by-value "
                          "non-fixed-size parameter ", v->name, " is in scope, as it is for "
                          "the whole body (§7.8): take it by reference or as a slice"));
            HoldLocal(i, v,
                      cat(FrameFnName(i), " calls into its recursive cycle while non-fixed-size "
                          "local ", v->name, " (declared at ", Where(v->line), ") is in scope "
                          "(§7.8): end its scope before the call"));
        }
    }
    for (auto i = fi; i <= last; i++) CycleCallTemps(i, callnode);
    CycleCallResult(spec, callnode);
}

// The non-fixed-size local v of frame fi holds a data stack across a call
// into the frame's recursive cycle. That is the stack the function was given
// for its result where v is the local it returns (§7.3), which the body
// tells only once all of it is checked: `error` waits until then
// (ResultLocals). What a function value's body declares is never a result.
inline void TypeCheck::HoldLocal(int fi, VarDef *v, string error) {
    auto &f = frames[fi];
    if (!f.spec || !f.sf || f.isfunval || f.isdefault) Error(f.cyclecall, error);
    for (auto &h : f.heldlocals) if (h.v == v) return;
    f.heldlocals.push_back({ v, f.cyclecall, std::move(error) });
}

// Each local that spec's body, frame f's, held across a call into its cycle
// must be a result built where the caller wants it, as codegen builds it
// (DetectNrvo): the local every return hands back, of the result's own type,
// or a resizable array of the elements of a variable-array result.
inline void TypeCheck::ResultLocals(FnSpec *spec, Frame &f) {
    for (auto &h : f.heldlocals) {
        auto inplace = false;
        string why;   // It is a result, and yet not built there.
        for (size_t j = 0; j < spec->rets.size() && !inplace; j++) {
            auto rt = spec->rets[j], t = h.v->type;
            if (ClassOf(rt) == SC_FIXED) continue;
            auto run = IsArrayKind(rt, A_VAR) && t->kind == TY_ARRAY &&
                       ClassOf(t) == SC_RESIZABLE && TypeEq(t->arr->sub, rt->arr->sub);
            if (!run && !TypeEq(t, rt)) continue;
            NamedResultStop ns;
            inplace = goose::NamedResultOf(spec->body, spec->sf, spec->rets.size(), j, &ns) == h.v;
            if (ns.local == h.v) why = ns.why;
        }
        if (inplace) continue;
        if (!why.empty())
            Error(h.at, cat(h.error, "; it is not built where the result goes either: ", why,
                            " (§7.3)"));
        Error(h.at, cat(h.error, any_of(spec->rets.begin(), spec->rets.end(),
                                        [&](TypeExpr *rt) { return ClassOf(rt) != SC_FIXED; })
                                     ? "; only the local every return hands back may be, as "
                                       "it is built where the result goes" : ""));
    }
}

// Whether a call's value of type `from` is built where a `to` it was adapted
// to goes, rather than in a temporary the slot is filled from: codegen's
// CallBuildsAt and GenAdtAdapted. A fixed-size one is a C value, which takes
// no data stack.
inline bool TypeCheck::LandsAs(TypeExpr *from, TypeExpr *to) {
    if (ClassOf(from) == SC_FIXED || TopConstEq(from, to)) return true;
    if (ClassOf(to) == SC_FIXED) return false;
    if (from->kind == TY_ARRAY && to->kind == TY_ARRAY)
        return from->arr->akind != A_LIMITED && to->arr->akind != A_LIMITED &&
               TopConstEq(from->arr->sub, to->arr->sub);
    return from->kind == TY_VARIANT && to->kind == TY_ENUM && to->enu->varmode;
}

// The same of n, checked and adapted to the slot of a literal it is for. Only
// a call has a value of another type than its slot's.
inline bool TypeCheck::LandsInPlace(Node *n) {
    auto c = Is<Call>(n);
    if (!c || c->builtin == B_COPY || !c->exprtype) return true;
    auto from = c->fvbody ? c->fvbody->exprtype : c->rettypes.empty() ? nullptr : c->rettypes[0];
    return !from || LandsAs(from, c->exprtype);
}

// The value of n, just checked by the innermost frame (CheckV). One of
// non-fixed-size class that is no storage -- a call's result, a copy, a
// str, a literal, a construct's value -- is a temporary of its statement,
// held on a data stack of the activation until the statement ends (§9.2),
// which no call into the recursive cycle may be made across (§7.8). A
// non-fixed-size value the check itself built -- an array or struct
// literal, or the text print or str renders -- was under construction while
// its parts were checked, on such a stack, so a call into the cycle among
// them (the frame counts them, JoinCycle) held that stack across the call.
// Not so a literal built in place, whose parts are built there too, nor
// format, whose text goes into the storage it is given. A block's
// value is built at its call's destination, which codegen takes before the
// block's arguments and body run (EmitFvCall), so the calls into the cycle
// among them hold it unless it is in place.
inline void TypeCheck::NoteTemp(Node *n, const Val &v, int cyclecalls) {
    auto nonfixed = v.type && NeedsCycleStack(v.type);
    n->nftemp = nonfixed && !v.lvalue && !v.pointee;
    if (n->nftemp) NoteEffect(E_STACK);
    auto fi = (int)frames.size() - 1;
    if (frames[fi].cyclecalls == cyclecalls) return;
    if (auto c = Is<Call>(n); c && c->fvbody && nonfixed) {
        auto &path = StateOf(fi).nodepath;
        auto k = (int)path.size() - 1;
        if (k >= 0 && path[k].node == n && !BuiltInPlace(fi, k, { v.type }))
            Error(n, cat(FrameFnName(fi), " calls into its recursive cycle inside the block it "
                         "calls here, whose non-fixed-size value would land in a temporary, "
                         "holding a data stack across the call (§7.8): return it as the whole "
                         "result, or take an output buffer by reference and build into it in "
                         "place"));
        return;
    }
    const char *where = nullptr;
    if (auto c = Is<Call>(n)) {
        if (c->builtin == B_PRINT) where = "the arguments of print(...), whose text";
        else if (c->builtin == B_STR) where = "the arguments of str(...), whose text";
    } else if (Is<ArrayLit>(n) || Is<StructLit>(n)) {
        ForOperands(n, [&](Node *ch, HoldKind) {
            if (!LandsInPlace(ch))
                Error(ch, cat(FrameFnName(fi), " calls into its recursive cycle inside a literal "
                              "with ", ExprStr(ch), " in it, whose non-fixed-size result would "
                              "land in a temporary, holding a data stack across the call (§7.8): "
                              "return it as the type of the slot it is for"));
        });
        auto &path = StateOf(fi).nodepath;
        auto k = (int)path.size() - 1;
        if (nonfixed && !(k >= 0 && path[k].node == n && BuiltInPlace(fi, k, { v.type })))
            where = Is<ArrayLit>(n) ? "a non-fixed-size array literal, which"
                                    : "a non-fixed-size struct literal, which";
    }
    if (!where) return;
    Error(frames[fi].cyclecall,
          cat(FrameFnName(fi), " calls into its recursive cycle inside ", where, " is under "
              "construction (§7.8): a value under construction holds a data stack across the "
              "call; make the call in a statement of its own first, or take an output buffer "
              "by reference and build into it in place"));
}

// A non-fixed-size temporary among what n evaluated, where n ran whole
// before the point asked about: n itself where its value is one (`self`,
// false for an operand its parent builds in place), else one its operands
// built. A construct's parts run in scopes of their own, whose temporaries
// are released as each ends (codegen GenStmt, GenLoopBody), so only its
// value outlives it, and the head it evaluated before them: an if's
// condition and a match's scrutinee. So does the right operand of && and ||.
inline Node *TypeCheck::FindTemp(Node *n, bool self) {
    if (!n) return nullptr;
    if (self && n->nftemp) return n;
    if (auto ie = Is<IfExpr>(n)) return FindTemp(ie->cond);
    if (auto m = Is<MatchExpr>(n)) return FindTemp(m->scrutinee);
    if (Is<Block>(n) || Is<EarlyBlock>(n) || Is<LoopExpr>(n) || Is<While>(n) ||
        Is<ForLoop>(n) || Is<FunVal>(n) || Is<InlineBlock>(n))
        return nullptr;
    if (auto b = Is<Binary>(n); b && (b->op == T_ANDAND || b->op == T_OROR))
        return FindTemp(b->left);
    Node *found = nullptr;
    // A literal's parts are built where it is.
    if (Is<ArrayLit>(n) || Is<StructLit>(n)) {
        ForOperands(n, [&](Node *ch, HoldKind) {
            if (!found) found = FindTemp(ch, !LandsInPlace(ch));
        });
        return found;
    }
    n->Children([&](Node *ch) { if (!found) found = FindTemp(ch); });
    return found;
}

// Frame fi's call into the cycle (JoinCycle) is made at some point of its
// statement. What ran before that point and is still live: the earlier
// operands of every node on the path from the statement to the call, and
// the head of a construct the path enters a branch or body of -- an if's
// condition, a match's scrutinee, a while's condition, a for's sequence --
// which codegen evaluates in the scope around the construct. A non-fixed-
// size temporary among them lives to the end of the statement (§9.2), on a
// data stack of the calling activation, so the call would take a stack per
// activation for it (§7.8). An operand its parent builds in place -- a
// returned value, a local's initializer, an assigned value, a pushed or
// appended element, a part of a literal, which itself has to be (NoteTemp) --
// is no temporary itself, though what it evaluated may be.
inline void TypeCheck::CycleCallTemps(int fi, Node *callnode) {
    auto &path = StateOf(fi).nodepath;
    for (size_t k = 0; k < path.size(); k++) {
        auto &e = path[k];
        if (e.frame != fi) continue;
        auto n = e.node;
        auto inplace = [&](int at, Node *ch) {
            if (Is<Return>(n) || Is<VarDecl>(n)) return true;
            if (Is<ArrayLit>(n) || Is<StructLit>(n)) return LandsInPlace(ch);
            if (auto a = Is<Assign>(n)) return at == 1 && a->op == T_ASSIGN;
            auto c = Is<Call>(n);
            return c && (c->builtin == B_PUSH || c->builtin == B_APPEND) && at == 1;
        };
        Node *t = nullptr;
        auto i = 0;
        auto direct = false;
        ForOperands(n, [&](Node *ch, HoldKind) {
            auto at = i++;
            if (t || at >= e.pos) return;
            t = FindTemp(ch, !inplace(at, ch));
            direct = t == ch && n == callnode;
        });
        if (!t && k + 1 < path.size()) {
            auto next = path[k + 1].node;
            if (auto ie = Is<IfExpr>(n)) {
                if (next != ie->cond) t = FindTemp(ie->cond);
            } else if (auto m = Is<MatchExpr>(n)) {
                if (next != m->scrutinee) t = FindTemp(m->scrutinee);
            } else if (auto w = Is<While>(n)) {
                if (next != w->cond) t = FindTemp(w->cond);
            } else if (auto fl = Is<ForLoop>(n)) {
                auto r = Is<RangeExpr>(fl->iter);
                if (next != fl->iter && !(r && (next == r->lo || next == r->hi)))
                    t = FindTemp(fl->iter);
            }
        }
        if (!t) continue;
        if (direct)
            Error(frames[fi].cyclecall,
                  cat(FrameFnName(fi), " calls into its recursive cycle with the non-fixed-size "
                      "temporary ", ExprStr(t), " as an argument (§7.8): pass it in from outside "
                      "the cycle"));
        Error(frames[fi].cyclecall,
              cat(FrameFnName(fi), " calls into its recursive cycle while the non-fixed-size "
                  "temporary ", ExprStr(t), " (evaluated at ", Where(t->line), ") is live "
                  "(§7.8): a temporary lives to the end of its statement, so build it in a "
                  "statement before the call, or pass it in from outside the cycle"));
    }
}

// The result of each frame's call into the cycle (JoinCycle), where it is
// of non-fixed-size class, must be built in place (BuiltInPlace). A frame's
// call is the innermost call on its path, whose callee's body the next
// frame checks. A frame calling a block makes its call into the cycle
// through the block's body, whose value is not known before the body's
// check ends: NoteTemp checks that call then. A frame taking a default
// makes none: the default's frame does.
inline void TypeCheck::CycleCallResult(FnSpec *spec, Node *callnode) {
    auto last = (int)frames.size() - 1;
    auto fi = FrameOfSpec(CycleHead(spec));
    if (fi < 0) fi = 0;
    for (auto i = fi; i <= last; i++) {
        if (!frames[i].spec) continue;
        auto callee = i == last ? spec : frames[i + 1].spec;
        if (i < last && (!callee || !frames[i + 1].sf || frames[i + 1].isfunval)) continue;
        auto nonfixed = false;
        for (auto rt : callee->rets) nonfixed |= ClassOf(rt) != SC_FIXED;
        if (!nonfixed) continue;
        auto &path = StateOf(i).nodepath;
        auto k = (int)path.size() - 1;
        while (k >= 0 && (path[k].frame != i || !Is<Call>(path[k].node))) k--;
        if (k < 0 || (i == last && path[k].node != callnode)) continue;
        if (BuiltInPlace(i, k, callee->rets)) continue;
        Error(path[k].node, cat(FrameFnName(i), " calls into its recursive cycle through ",
                                callee->sf->name, ", whose non-fixed-size result would land in "
                                "a temporary here, holding a data stack across the call (§7.8): "
                                "return it as the whole result, or take an output buffer by "
                                "reference and build into it in place"));
    }
}

// Whether the non-fixed-size value of path[k], a node of frame fi's
// statement, of types `rets` (several for a call forwarding them all, §7.1),
// is built where its destination is rather than in a temporary of the
// statement: a data stack taken before the value is built, and held across
// the calls into the recursive cycle made meanwhile (§7.8). It is where the
// destination is the caller's, the value being the whole value of a return
// of the same result types (forwarded, codegen GenNormalReturn, or built in
// a long-distance return's channels, GenFromReturn), reached through the
// constructs whose value it is (a block's tail, a branch, a break's value),
// or as a part of a literal that is such a value (whose own check, NoteTemp,
// asks the rest); resizable storage the value is pushed or appended into, built in place at
// its top (which §1.3(4) then rejects where the callee grows that storage,
// as every function of a cycle appending into it does); or a local being
// initialized, which CheckCycleInit reports. An assignment's value is one
// whose callee may use the target, rejected by §4.4 before this. A function
// value's body and a default are checked in frames of their own on the path
// of the statement taking them: a function value's body's value lands where
// its call's does, which NoteTemp checks once the body's check ends, and a
// default's in the argument or field taking it.
inline bool TypeCheck::BuiltInPlace(int fi, int k, const vector<TypeExpr *> &rets) {
    auto &path = StateOf(fi).nodepath;
    auto part = false;
    auto returned = [&](FnSpec *target, size_t at, size_t count) {
        if (part) return true;
        if (!target || !target->retsknown) return false;
        if (count == 1 && rets.size() > 1) {
            // A single call forwarding every result (§7.1).
            if (target->rets.size() != rets.size()) return false;
            for (size_t r = 0; r < rets.size(); r++)
                if (!TypeEq(rets[r], target->rets[r])) return false;
            return true;
        }
        return rets.size() == 1 && at < target->rets.size() &&
               LandsAs(rets[0], target->rets[at]);
    };
    auto exiting = false;
    for (k--; k >= 0; k--) {
        auto parent = path[k].node, child = path[k + 1].node;
        // Out of a function value's body, or out of a default.
        if (path[k].frame != fi) {
            auto c = Is<Call>(parent);
            return !exiting && frames[fi].tailvalue && c && c->fvbody && c->fvbody->tail == child;
        }
        // A break's value lands where the loop or block it exits delivers
        // its own; nothing between them consumes it.
        if (exiting) {
            if (Is<LoopExpr>(parent) || Is<EarlyBlock>(parent)) exiting = false;
            else if (Is<While>(parent) || Is<ForLoop>(parent)) return false;
            continue;
        }
        if (Is<Break>(parent)) { exiting = true; continue; }
        if (auto b = Is<Block>(parent)) { if (b->tail == child) continue; return false; }
        if (auto ie = Is<IfExpr>(parent)) { if (child != ie->cond) continue; return false; }
        if (auto m = Is<MatchExpr>(parent)) { if (child != m->scrutinee) continue; return false; }
        if (Is<EarlyBlock>(parent) || Is<LoopExpr>(parent)) continue;
        if (Is<ArrayLit>(parent) || Is<StructLit>(parent)) { part = true; continue; }
        if (auto r = Is<Return>(parent)) {
            size_t at = 0;
            while (at < r->vals.size() && r->vals[at] != child) at++;
            return returned(r->targetspec, at, r->vals.size());
        }
        if (auto c = Is<Call>(parent))
            return (c->builtin == B_PUSH || c->builtin == B_APPEND) && OperandIndex(c, child) == 1;
        return Is<VarDecl>(parent) != nullptr;
    }
    // Off the top of the path through constructs whose value it is: the
    // body's tail, which is returned (CheckSpecBodyOnce), else a statement
    // whose value is dropped.
    auto body = frames[fi].isfunval ? nullptr : frames[fi].spec->body;
    return !exiting && body && path[0].node == body->tail && returned(frames[fi].spec, 0, 1);
}

// A cycle's back edges take the roots of its functions' results before their
// returns are checked (§7.8): a function in one declares a reference result
// rather than inferring it from a return.
inline void TypeCheck::NoInferredRefResult(FnSpec *spec, Line at) {
    if (!spec->sf || spec->sf->has_rets) return;
    for (auto rt : spec->rets)
        if (IsPlainRef(rt))
            Error(at, cat("function ", spec->sf->name, " is in a recursive cycle and returns "
                          "a reference, which needs an explicit result type (§7.8)"));
}

// The function whose body frame fi checks: a function value's is the one it
// is written in, a field default's the one constructing the value.
inline string_view TypeCheck::FrameFnName(int fi) {
    for (; fi >= 0; fi--)
        if (frames[fi].sf) return frames[fi].sf->name;
    return "global initialization";
}

// The root a synthetic parameter class stands for, followed back through
// the call sites that created it to a real variable (or null for static
// data).
inline VarDef *TypeCheck::UltimateRoot(VarDef *v) {
    while (v && v->classfrom) v = v->classfrom;
    return v;
}

// Whether two roots stand for one variable, or for one field of one root
// struct.
inline bool TypeCheck::SameStorage(VarDef *a, VarDef *b) {
    a = UltimateRoot(a);
    b = UltimateRoot(b);
    if (a == b) return true;
    return a && b && a->componentbase && b->componentbase &&
           a->componentfield == b->componentfield && TypeEq(a->componentbase, b->componentbase) &&
           SameStorage(a->componentowner, b->componentowner);
}

// References in a pool class (VarDef::poolclass) may be stored inside a
// recursive cycle, which is sound only while every activation's pool
// parameters name the pools the entry call passed: the reused spec's
// stores were proven against those. A back edge that passes a different
// pool, or swaps two, is rejected here.
inline void TypeCheck::ValidatePoolArgs(FnSpec *spec, vector<Val> &argvals, Node *callnode) {
    for (size_t i = 0; i < spec->params.size() && i < argvals.size(); i++) {
        auto pr = ParamClass(spec, i);
        auto av = ClassArgRoots(spec->argtypes[i], argvals[i]);
        if (!pr || av.None()) continue;   // Nowhere yet: the next round knows.
        // A named pool is part of the specialization key everywhere else,
        // but a back edge reuses the in-progress spec whatever its roots.
        if (pr->classpool &&
            (!av.Exact() || PoolOf(av.Root()) != pr->classpool))
            Error(callnode, cat("recursive call passes ", spec->params[i]->name,
                                " rooted outside ", pr->classpool->name,
                                ", which the cycle's entry call rooted there (§3.9)"));
        if (!pr->poolclass) continue;
        if (!av.Exact() || !SameStorage(pr, av.Root()))
            Error(callnode, cat("recursive call passes ", spec->params[i]->name,
                                " rooted differently from the cycle's entry call; this "
                                "parameter must keep the same storage throughout the cycle (§7.8)"));
    }
}

// A call back into a recursive cycle that passes a threaded class
// (ThreadedClass) other storage than the call that created it keeps it
// threaded, but bounded, where what it passes points outside the cycle
// (PointsOutside), and breaks it otherwise; one that passes it a class of
// the calling activation keeps it threaded only while that class stays so.
// A call to a finished member of a cycle still being checked counts as
// well, not only a back edge: the body's calls back into the cycle were
// checked with what the member was first given, so they pass on whatever
// this call gives it.
inline void TypeCheck::ValidateThreadArgs(FnSpec *spec, vector<Val> &argvals, Node *callnode) {
    for (size_t i = 0; i < spec->params.size() && i < argvals.size(); i++) {
        auto pr = ParamClass(spec, i);
        auto it = pr ? threadedclasses.find(pr) : threadedclasses.end();
        if (it == threadedclasses.end() || it->second.broken) continue;
        // A holder's class is what its references point at.
        auto holder = !IsRefOrSlice(spec->argtypes[i]);
        auto av = holder ? ContentsOf(argvals[i]) : argvals[i].AsRoots();
        if (av.None()) continue;   // Nowhere yet, or nothing: the next round knows.
        auto ar = av.Root();
        if (av.Exact() && ar == pr) continue;
        // A class read through a threaded one takes what is read through it
        // or rooted at it.
        auto rooted = !holder && (av.Exact() || (it->second.bounded && av.alts.size() == 1));
        auto why = cat(spec->inprogress ? "the recursive call at " : "the call at ",
                       Where(callnode->line), " passes ", spec->params[i]->name,
                       " rooted differently from ",
                       spec->inprogress ? "the cycle's entry call"
                                        : cat("the first call of ", spec->sf->name));
        if (rooted && UltimateRoot(pr) == UltimateRoot(ar) && ThreadedChain(ar)) {
            if (auto at = threadedclasses.find(ar); at != threadedclasses.end()) {
                auto &heirs = at->second.heirs;
                if (find(heirs.begin(), heirs.end(), pr) == heirs.end()) heirs.push_back(pr);
            }
        } else if (vector<VarDef *> through; PointsOutside(pr, av, through)) {
            for (auto r : through) {
                auto &heirs = threadedclasses[r].heirs;
                if (find(heirs.begin(), heirs.end(), pr) == heirs.end()) heirs.push_back(pr);
            }
            BoundThread(pr, why);
            // A field of another class's root struct is reached through it
            // too, though it is storage the cycle may store into.
            auto viaother = [&](const RootAlt &a) {
                auto r = a.root;
                while (r && r->componentowner) r = r->componentowner;
                return r != a.root && r != pr && IsClassRoot(r);
            };
            if (!through.empty() || av.Any(viaother)) ThreadElsewhere(pr, why);
        } else {
            Unthread(pr, why);
        }
    }
}

// Whether each place v may point is outside the recursive cycle, and
// outlives what threaded class pr stands for, so that pr points outside the
// cycle in every activation when given v: storage pr leads to (pr itself, or
// a bound at it, as what was read through it or out of storage only ever
// given what pr points at is), storage the cycle may store into (a global, a
// pool, a local of an enclosing function outside the cycle, or a bound at
// one, as what was read out of it is: the cycle store rule keeps references
// into the cycle out of it), or a threaded class that points outside the
// cycle, which `through` collects.
inline bool TypeCheck::PointsOutside(VarDef *pr, const Roots &v, vector<VarDef *> &through) {
    return !v.unknown && v.All([&](const RootAlt &a) {
        if (a.root == pr) return true;
        if (Depth(a.root) > Depth(pr)) return false;
        if (CycleStorable(a.root)) return true;
        if (!ThreadStorable(a.root)) return false;
        through.push_back(a.root);
        return true;
    });
}

// Whether what is rooted at r is the same storage in every activation, as
// far as the parameter classes it was passed through tell: a pool class's
// always is, and any other class's while it is threaded, unless it was
// read through one (ThreadedClass::bounded). A class is known by the root it
// was created from: a variable whose declaration is being checked has no
// type yet either.
inline bool TypeCheck::ThreadedChain(VarDef *r) {
    if (!r || !r->classfrom || r->poolclass) return true;
    auto it = threadedclasses.find(r);
    return it != threadedclasses.end() && !it->second.broken && !it->second.bounded;
}

// A class its creating call rooted exactly (CheckSpecBody): threaded until a
// call back into its cycle passes something else, and only while the class
// its argument was rooted at, if any, stays threaded, since each activation
// of that class's function makes the call anew with what it was given.
inline void TypeCheck::NoteThreadedClass(VarDef *cls) {
    auto from = cls->classfrom;
    ThreadedClass *parent = nullptr;
    if (from && from->classfrom && !from->poolclass) {
        auto it = threadedclasses.find(from);
        if (it == threadedclasses.end()) return;
        parent = &it->second;
    }
    auto &tc = threadedclasses[cls];
    if (!parent) return;
    tc.bounded = parent->bounded;
    if (parent->broken) {
        tc.broken = true;
        tc.why = parent->why;
    } else {
        parent->heirs.push_back(cls);
    }
}

// Whether a reference rooted at r may be stored inside a recursive cycle
// for as long as r's class stays threaded: the argument the class stands
// for is rooted outside the cycle, in storage every activation shares.
inline bool TypeCheck::ThreadStorable(VarDef *r) {
    auto it = threadedclasses.find(r);
    if (it == threadedclasses.end() || it->second.broken) return false;
    auto u = UltimateRoot(r);
    return u && (u->isglobal ||
                 (u->ownerspec && !u->ownerspec->incycle && !u->ownerspec->sf->isrec));
}

// A threaded class is broken, as `why` says: by a call back into its cycle,
// or by a return the cycle cannot store that a result rooted at it may be. A
// store that relied on it is an error there, and so is every store to come.
// The classes whose threading rests on it break with it.
inline void TypeCheck::Unthread(VarDef *cls, const string &why) {
    auto it = threadedclasses.find(cls);
    if (it == threadedclasses.end() || it->second.broken) return;
    auto &tc = it->second;
    tc.broken = true;
    tc.why = why;
    for (size_t k = 0; k < tc.heirs.size(); k++) Unthread(tc.heirs[k], why);
}

// A threaded class still points outside its cycle in every activation, but
// no longer at the same storage, as `why` says: a store relying on what it
// leads to being that storage is an error there, as is every one to come.
// The classes resting on it are bounded with it.
inline void TypeCheck::BoundThread(VarDef *cls, const string &why) {
    auto it = threadedclasses.find(cls);
    if (it == threadedclasses.end() || it->second.broken || it->second.bounded) return;
    auto &tc = it->second;
    tc.bounded = true;
    tc.why = why;
    threadbounds++;
    for (size_t k = 0; k < tc.heirs.size(); k++) BoundThread(tc.heirs[k], why);
}

// A threaded class a call back into its cycle passes storage reached
// through another threaded class (ThreadedClass::elsewhere), as `why` says,
// and the classes resting on it.
inline void TypeCheck::ThreadElsewhere(VarDef *cls, const string &why) {
    auto it = threadedclasses.find(cls);
    if (it == threadedclasses.end() || it->second.broken || it->second.elsewhere) return;
    auto &tc = it->second;
    tc.elsewhere = true;
    tc.why = why;
    threadbounds++;
    for (size_t k = 0; k < tc.heirs.size(); k++) ThreadElsewhere(tc.heirs[k], why);
}

// Whether a reference rooted at r may lie in storage that the entry call's
// arguments of r's cycle do not name: r's class is not threaded, or a call
// back into the cycle passes it storage reached through another class.
inline bool TypeCheck::ThreadedElsewhere(VarDef *r) {
    auto it = threadedclasses.find(r);
    return it == threadedclasses.end() || it->second.broken || it->second.elsewhere;
}

// The cycle store rule's diagnostic (§7.8), with what broke or bounded the
// threaded class the stored reference is rooted at, where it is one, and
// `more`.
inline string TypeCheck::CycleStoreError(VarDef *root, const string &more) {
    string s = "references may only be passed down, not stored, inside a recursive cycle (§7.8)";
    auto sep = ": ";
    if (auto it = threadedclasses.find(root);
        it != threadedclasses.end() && !it->second.why.empty()) {
        Append(s, sep, it->second.why);
        sep = "; ";
    }
    if (!more.empty()) Append(s, sep, more);
    return s;
}

// spec's `return from` target t on one call path that reaches spec, of n
// entries, outermost first: step(i) is a (function, specialization) pair,
// with no function for a function value's body, which `from` cannot name.
// The innermost call on it of a function the return names must be t (§7.9),
// and every specialization after it lies between them, needing t as well. On
// the path of a function nothing calls there may be none (`uncalled`).
template<typename F>
void TypeCheck::NeedOnPath(FnSpec *spec, FnSpec::Need need, Node *at, int n, F step) {
    auto found = n - 1;
    while (found >= 0 && !need.Names(step(found).first)) found--;
    auto name = need.named->front()->name;
    if (found < 0 && !uncalled)
        Error(at, cat("call to ", spec->sf->name, " requires an enclosing call of ", name,
                      " (it does `return ... from ", name, "`)"));
    if (found >= 0 && step(found).second != need.target)
        Error(at, "recursive call changes the enclosing specialization of a long-distance return");
    for (auto i = found + 1; i < n; i++) AddNeed(step(i).second, need);
}

// `return from` targets recorded by a callee must be live on every
// compile-time call path (§7.9); cached reuse re-validates here.
inline void TypeCheck::ValidateNeeds(FnSpec *spec, Node *callnode) {
    for (size_t k = 0; k < spec->neednames.size(); k++)
        NeedOnPath(spec, spec->neednames[k], callnode, (int)frames.size(), [&](int i) {
            return pair<SFunction *, FnSpec *>(frames[i].isfunval ? nullptr : frames[i].sf,
                                               frames[i].spec);
        });
}

// Records a `return from` target on a spec, and on every path a call reached
// it by before the target was known. The target needs nothing of itself: a
// function value's body the target's own body calls stands on a path as the
// target's specialization, which the return lands in.
inline void TypeCheck::AddNeed(FnSpec *s, FnSpec::Need need) {
    if (!s || s == need.target) return;
    if (find(s->neednames.begin(), s->neednames.end(), need) != s->neednames.end()) return;
    s->needs.insert(need.target);
    s->neednames.push_back(need);
    for (auto &e : s->neededges)
        NeedOnPath(s, need, e.first, (int)e.second.size(), [&](int i) { return e.second[i]; });
}

// A fixed-size value C takes by value (§7.10): a scalar, bool, or a flat
// fixed struct or array (packed, no references).
inline bool TypeCheck::ExternValueOk(TypeExpr *t, string &why) {
    if (HoldsIndexT(t)) {
        why = "C code is not checked against the array an index type names (§3.11)";
        return false;
    }
    switch (t->kind) {
        case TY_INT:
            if (t->intstorage == IS_VARINT) { why = "varints have no C form"; return false; }
            return true;
        case TY_FLT: case TY_BOOL: return true;
        case TY_REF: case TY_SLICE: why = "nested references and slices do not cross"; return false;
        default: break;
    }
    if (ClassOf(t) != SC_FIXED) { why = "only fixed-size values cross by value"; return false; }
    if (!IsFlat(t)) { why = "values holding references do not cross"; return false; }
    return true;
}

inline bool TypeCheck::ExternParamOk(TypeExpr *t, string &why) {
    if (t->kind == TY_REF) {
        if (t->ref->optional || t->ref->lenstorage >= 0) {
            why = "only plain references cross";
            return false;
        }
        auto s = t->ref->sub;
        // A resizable crosses as its header and stack (gs_rref), and C sees
        // its elements as blocks of their packed size.
        if (s->kind == TY_ARRAY && s->arr->akind == A_GROW) return ExternValueOk(s->arr->sub, why);
        return ExternValueOk(s, why);
    }
    if (t->kind == TY_SLICE) return ExternValueOk(t->sub, why);
    return ExternValueOk(t, why);
}

// A value a member of an extern block passes or returns by value goes to C
// compiled against the library's own types, not Goose's, so its C type must
// pass the same way as theirs. A `pad` is a byte array in the generated C,
// where the library's struct has padding the calling convention passes
// nothing in: `{ f32, pad 4, f64 }` goes in an integer register where C's
// `{ float; double; }` goes in two float ones (x86-64 System V), so such a
// value crosses by reference, which passes a pointer either way. A static
// extern is compiled against the Goose type itself (goose.h) and agrees.
inline bool TypeCheck::DylibValueOk(SFunction *sf, TypeExpr *t, string &why) {
    if (sf->dylib.empty() || t->kind == TY_REF || t->kind == TY_SLICE) return true;
    auto padded = Reaches(t, [&](TypeExpr *t) {
        if (t->kind != TY_STRUCT) return false;
        for (auto &f : GetStructInst(t)->st->fields) if (f.ispad) return true;
        return false;
    });
    if (!padded) return true;
    why = "a struct with pad passes by value unlike the library's own struct, whose padding "
          "the calling convention leaves out; pass it by reference (§7.10)";
    return false;
}

// The C keywords, which no symbol the generated C names can be.
inline bool IsCKeyword(string_view n) {
    static const unordered_set<string_view> ckeywords = {
        "auto", "break", "case", "char", "const", "continue", "default", "do", "double",
        "else", "enum", "extern", "float", "for", "goto", "if", "inline", "int", "long",
        "register", "restrict", "return", "short", "signed", "sizeof", "static", "struct",
        "switch", "typedef", "union", "unsigned", "void", "volatile", "while", "_Alignas",
        "_Alignof", "_Atomic", "_Bool", "_Complex", "_Generic", "_Imaginary", "_Noreturn",
        "_Static_assert", "_Thread_local"
    };
    return ckeywords.count(n) != 0;
}

// An extern declaration (§7.10) has typed parameters of C-crossing
// shapes, at most one fixed-size return, and no body to check.
inline void TypeCheck::CheckExternSpec(FnSpec *spec) {
    auto sf = spec->sf;
    if (!sf->ispure) spec->effects |= sf->texteffects |= E_EXTERN;
    if (ast.packages[ast.filepkg[sf->line.fileidx]].main_thread_only)
        spec->effects |= E_MAIN_THREAD;
    if (!sf->generics.empty())
        Error(sf->line, cat("extern fn ", sf->name, " cannot be generic"));
    // The symbol is written into the C as a name, the prototype's or the
    // pointer's a dynamic extern is called through, so it is a C
    // identifier: a leading underscore allowed, since the symbol is C's
    // own (_exit), and a keyword not, since the C would not compile.
    auto ident = !sf->cname.empty() && !isdigit((unsigned char)sf->cname[0]);
    for (auto c : sf->cname)
        if (!(isalnum((unsigned char)c) || c == '_')) ident = false;
    if (!ident)
        Error(sf->line, cat("extern fn ", sf->name, ": C symbol \"", sf->cname,
                            "\" is not a C identifier"));
    else if (IsCKeyword(sf->cname))
        Error(sf->line, cat("extern fn ", sf->name, ": C symbol ", sf->cname,
                            " is a C keyword"));
    for (size_t i = 0; i < sf->params.size(); i++) {
        auto &p = sf->params[i];
        if (!p.type) Error(sf->line, cat("extern fn ", sf->name, ": parameter ", p.name,
                                         " needs a type"));
        auto pt = spec->argtypes[i];
        ValidateType(pt, sf->line, VT_PARAM);
        CheckDistinctParam(sf, i, pt);
        string why;
        // A linear value crosses as its bits: the obligation is C's from there.
        auto shape = ast.BorrowedOf(pt);
        if (!ExternParamOk(shape, why) || !DylibValueOk(sf, shape, why))
            Error(sf->line, cat("extern fn ", sf->name, ": parameter ", p.name, " of type ",
                                TypeStr(pt), " cannot cross to C: ", why));
        auto vd = ast.NewVarDef();
        vd->name = p.name;
        vd->type = pt;
        vd->line = p.line.line ? p.line : sf->line;
        vd->isparam = true;
        vd->ownerspec = spec;
        spec->params.push_back(vd);
    }
    if (sf->rets.size() > 1)
        Error(sf->line, cat("extern fn ", sf->name, " returns at most one value"));
    spec->rets.clear();
    for (auto rt : sf->rets) {
        auto t = Subst(rt);
        ValidateType(t, sf->line, VT_LOCAL);
        string why;
        auto shape = ast.BorrowedOf(t);
        if (!ExternValueOk(shape, why) || !DylibValueOk(sf, shape, why))
            Error(sf->line, cat("extern fn ", sf->name, " cannot return ", TypeStr(t), ": ",
                                why));
        spec->rets.push_back(t);
    }
    spec->retsknown = true;
    spec->inprogress = false;
}

inline void TypeCheck::CheckExport(SFunction *sf) {
    if (sf->brokensig) throw Abandoned {};
    auto fail = [&](const string &why) {
        Error(sf->line, cat("export fn ", sf->name, ": ", why));
    };
    if (sf->isnested || sf->isthread || sf->isextern)
        fail("must be a top-level Goose function");
    if (!sf->generics.empty()) fail("cannot be generic");
    if (sf->cname.empty()) fail("needs a C symbol");
    if (sf->cname == "main" || sf->cname == "goose_init" || sf->cname == "goose_exit")
        fail(cat("C symbol ", sf->cname, " is reserved"));
    if (sf->cname.rfind("gs_", 0) == 0)
        fail("C symbols beginning with gs_ are reserved for Goose internals");
    auto valid_ident = [](string_view n) {
        if (n.empty() || n[0] == '_' || !isalpha((unsigned char)n[0])) return false;
        for (auto c : n)
            if (!(isalnum((unsigned char)c) || c == '_')) return false;
        return true;
    };
    if (!valid_ident(sf->cname)) fail("C symbol must be a C identifier");
    // The symbol is emitted as written, so a C host can ask for a name; a
    // keyword is refused here rather than left to a C compiler's error.
    if (IsCKeyword(sf->cname)) fail("C symbol cannot be a C keyword");
    for (auto other : ast.functions) {
        if (other != sf && other->isexport && other->cname == sf->cname)
            fail(cat("C symbol ", sf->cname, " is exported more than once"));
        // The wrapper runs the export on the stacks of whatever Goose code is
        // running, whose tops that code may still hold in locals; only a C
        // host may call it, between its calls into Goose (§7.11).
        if (other->isextern && other->dylib.empty() && other->cname == sf->cname)
            Error(other->line, cat("extern fn ", other->name, " is the C symbol of export fn ",
                                   sf->name, ": call ", sf->name,
                                   " directly; only a C host may call an export (§7.11)"));
    }
    for (auto &p : sf->params) {
        if (!p.type) fail(cat("parameter ", p.name, " needs a type"));
        if (p.defaultval) fail(cat("parameter ", p.name, " cannot have a default"));
    }
    for (auto sp : sf->specs)
        if (!sp->failed && !sp->neednames.empty())
            fail(cat("cannot use return ... from across the C boundary: it must be within a call "
                     "of ", sp->neednames[0].named->front()->name));
    if (sf->specs.size() != 1)
        fail("could not resolve one concrete function signature");
    auto spec = sf->specs[0];
    // Its check failed (FnSpec::failed), which was reported: nothing more
    // can be said of the export.
    if (spec->failed) throw Abandoned {};
    if (spec->params.size() != sf->params.size())
        fail("could not resolve one concrete function signature");
    for (size_t i = 0; i < spec->argtypes.size(); i++) {
        auto t = spec->argtypes[i];
        ValidateType(t, sf->line, VT_PARAM);
        string why;
        if (!ExternParamOk(t, why))
            fail(cat("parameter ", sf->params[i].name, " of type ", TypeStr(t),
                     " cannot cross to C: ", why));
        if (CarriesPool(t))
            fail(cat("parameter ", sf->params[i].name,
                     " uses a reusable pool and has no public C representation"));
        if (t->kind == TY_REF && t->ref->sub->kind == TY_ARRAY &&
            t->ref->sub->arr->akind == A_GROW && IsU8(t->ref->sub->arr->sub))
            fail(cat("parameter ", sf->params[i].name,
                     " is a Goose string builder and cannot be passed from C"));
    }
    if (spec->rets.size() > 1) fail("returns at most one value");
    if (!sf->has_rets && !spec->rets.empty())
        fail("a returned value needs an explicit return type");
    for (auto t : spec->rets) {
        ValidateType(t, sf->line, VT_LOCAL);
        if (t->kind == TY_SLICE && IsU8(t->sub)) {
            if (!t->cq)
                fail("a returned u8 slice must be read-only (const u8[:])");
            continue;
        }
        string why;
        if (!ExternValueOk(t, why))
            fail(cat("cannot return ", TypeStr(t), " to C: ", why));
    }
}

// The depth a parameter class takes in the body a call here enters: its
// call-site root's. A temporary of the calling statement outlives every
// activation that statement starts, so it takes the body's own outermost
// scope, the one past this: the callee may keep it in its locals, but not
// in the caller's storage.
inline int TypeCheck::ClassDepth(VarDef *r) {
    return IsTemp(r) ? CurDepth() + 1 : Depth(r);
}

// How deep the variables a body can name outside itself may be, besides the
// globals: those of the lexical environment it is nested in and of the ones
// its function values were written in. Each of those is a frame on the call
// path, and its variables lie within the scopes that frame has open.
inline int TypeCheck::EnvReach(const MatchInfo &mi) {
    auto reach = 0;
    auto add = [&](FnSpec *env, int fi) {
        if (!env && fi < 0) return;
        auto open = fi < 0 || fi + 1 == (int)frames.size() ? CurDepth() : frames[fi + 1].scopebase;
        reach = max(reach, open);
    };
    add(mi.env, LexFrame(mi.env, mi.sf));
    for (auto &fv : mi.fnvals) add(fv.second.env, LexFrame(fv.second));
    return reach;
}

// A specialization's body, checked once -- or, for the head of a recursive
// cycle, as many times as it takes for what the cycle's members record (the
// normal completion, return roots, shrinks, growths, stores and rebinds, and
// the threaded classes that broke or were bounded) to settle, and the facts
// about the variables outside the cycle's activations (CycleRound). Each round reads
// the round before's records at its back edges (RecordOf), and the first
// reads none: a back edge may return, has no other effects and a result that
// points nowhere yet, which every rule passes by. Every member is checked again in
// each round (FnSpec::stale, GetOrCreateSpec) with the class roots its first
// round made, so a store it made before a call joined it to the cycle is
// checked as inside it, and one relying on a class a later call broke finds
// it broken. A member the last round no longer reaches stays stale: its
// record, read by no call of that round, settled with nothing, so a call
// after the cycle is checked does not reuse it (GetOrCreateSpec).
inline void TypeCheck::CheckSpecBody(FnSpec *spec, vector<Val> *argvals, Line callline,
                                     Call *call) {
    ast.CheckCancel();
    // A coroutine's body is checked as its resume function's; nothing else
    // of a call (a case of a dispatch, a function value) reaches it.
    if (spec->sf->iscoro)
        Error(callline, cat(spec->sf->name, " is a coro fn, which is called by name from "
                            "another coro fn's body, or started with the literal ",
                            spec->sf->name, " { ... } (§7.16)"));
    struct RoundScope {
        TypeCheck &tc;
        RoundScope(TypeCheck &t) : tc(t) { tc.cyclerounds.push_back({ tc.CurDepth(), false }); }
        ~RoundScope() { tc.cyclerounds.pop_back(); }
    } roundscope(*this);
    CheckSpecBodyOnce(spec, argvals, callline, call);
    if (spec->incycle && CycleHead(spec) == spec) ShareCycleEffects(spec);
    while (spec->incycle && CycleHead(spec) == spec) {
        // Bound cycles that do not settle. Completion proofs accumulate, but
        // pruning a newly unreachable continuation can remove other effects.
        if (spec->rounds >= 8)
            Error(callline, cat("the recursive cycle through ", spec->sf->name,
                                " does not settle (internal limit of 8 rounds)"));
        auto broken = 0;
        for (auto &[cls, tc] : threadedclasses) broken += tc.broken;
        auto bounds = threadbounds;
        auto members = spec->cyclemembers;
        if (getenv("GOOSE_ROUNDS"))
            fprintf(stderr, "round %d of %.*s begins (%d members)\n", spec->rounds + 1,
                    (int)spec->sf->name.size(), spec->sf->name.data(), (int)members.size());
        for (auto m : members) {
            m->prev = make_unique<FnRecord>(std::exchange(m->record, FnRecord {}));
            m->record.given = m->prev->given;   // Only grows, so that it settles.
            m->stale = m != spec;
        }
        cyclerounds.back().changed = false;
        CheckSpecBodyOnce(spec, argvals, callline, call);
        for (auto &[cls, tc] : threadedclasses) broken -= tc.broken;
        auto outer = cyclerounds.back().changed;
        if (outer && getenv("GOOSE_ROUNDS"))
            fprintf(stderr, "round %d of %.*s: a variable outside it changed\n", spec->rounds,
                    (int)spec->sf->name.size(), spec->sf->name.data());
        auto settled = broken == 0 && bounds == threadbounds && !outer;
        // What a marked loop's body judged a member by holds only once no
        // member's summary grows.
        settled = !ShareCycleEffects(spec) && settled;
        for (auto m : members)
            if (!m->stale) settled = settled && SameRecord(m->record, *m->prev, m);
        for (auto m : members) m->prev = nullptr;
        if (settled) break;
    }
    if (spec->incycle && CycleHead(spec) == spec) ShareCycleEnvReads(spec);
}

inline bool TypeCheck::SameRecord(const FnRecord &a, const FnRecord &b, const FnSpec *spec) {
    // A root's `from` names a container of the round's own body, which
    // the next round makes anew.
    auto sameroots = [&](const Roots &x, const Roots &y) {
        return x.Same(y, Roots::Compare::Cycle);
    };
    // GOOSE_ROUNDS in the environment traces what keeps a cycle's rounds
    // going.
    auto why = [&](const char *what) {
        if (getenv("GOOSE_ROUNDS"))
            fprintf(stderr, "round %d of %.*s: %s changed\n", spec->rounds, (int)spec->sf->name.size(),
                    spec->sf->name.data(), what);
        return false;
    };
    auto sametype = [&](TypeExpr *x, TypeExpr *y) { return !x == !y && (!x || TypeEq(x, y)); };
    if (a.relativestores.size() != b.relativestores.size()) return why("relative destinations");
    for (auto &p : a.relativestores)
        if (none_of(b.relativestores.begin(), b.relativestores.end(), [&](const auto &q) {
                return p.result == q.result && sameroots(p.source, q.source) &&
                       sameroots(p.destination, q.destination);
            }))
            return why("relative destinations");
    if (a.given.size() != b.given.size() ||
        !std::equal(a.given.begin(), a.given.end(), b.given.begin(), sameroots))
        return why("arguments for null parameters");
    if (a.mayreturn != b.mayreturn) return why("normal completion");
    if (a.retroots.size() != b.retroots.size()) return why("returns");
    for (size_t i = 0; i < a.retroots.size(); i++) {
        auto &p = a.retroots[i], &q = b.retroots[i];
        if (!sameroots(p.alts, q.alts) || p.writable != q.writable || p.byteview != q.byteview ||
            p.freshview != q.freshview || p.set != q.set || p.heldparam != q.heldparam)
            return why("return roots");
    }
    if (a.shrinkexternals != b.shrinkexternals || a.shrinkparams != b.shrinkparams)
        return why("shrinks");
    auto samegrows = [&](const auto &x, const auto &y) {
        if (x.size() != y.size()) return false;
        for (auto i = x.begin(), j = y.begin(); i != x.end(); ++i, ++j) {
            if (i->first != j->first || i->second.size() != j->second.size()) return false;
            for (size_t k = 0; k < i->second.size(); k++)
                if (!sametype(i->second[k], j->second[k])) return false;
        }
        return true;
    };
    if (!samegrows(a.growexternals, b.growexternals) || !samegrows(a.growparams, b.growparams))
        return why("growths");
    if (a.reboundoptionals != b.reboundoptionals) return why("rebinds");
    auto samebounds = [&](const auto &x, const auto &y) {
        if (x.size() != y.size()) return false;
        for (size_t i = 0; i < x.size(); i++)
            if (x[i].key != y[i].key || x[i].balance != y[i].balance ||
                x[i].projected != y[i].projected ||
                !sametype(x[i].type, y[i].type))
                return false;
        return true;
    };
    if (!samebounds(a.shrinkexternalbounds, b.shrinkexternalbounds) ||
        !samebounds(a.shrinkparambounds, b.shrinkparambounds))
        return why("shrink bounds");
    if (a.liveshrinks.size() != b.liveshrinks.size()) return why("live shrinks");
    for (size_t i = 0; i < a.liveshrinks.size(); i++) {
        auto &p = a.liveshrinks[i], &q = b.liveshrinks[i];
        if (p.shrunk != q.shrunk || p.shrunkexact != q.shrunkexact ||
            p.shrunkprojected != q.shrunkprojected || p.live != q.live ||
            p.liveexact != q.liveexact || p.liveprojected != q.liveprojected ||
            p.byteview != q.byteview || p.growonly != q.growonly ||
            p.contents != q.contents || p.inplace != q.inplace || !sametype(p.bound, q.bound) ||
            !sametype(p.pointee, q.pointee))
            return why("live shrinks");
    }
    auto sameevents = [&](const StoreEvent &p, const StoreEvent &q) {
        return p.container == q.container && p.root == q.root && p.src == q.src &&
               p.exact == q.exact && p.byteview == q.byteview && p.bound == q.bound &&
               p.slot == q.slot && p.sliceref == q.sliceref && p.classread == q.classread &&
               sametype(p.pointee, q.pointee) && sametype(p.reached, q.reached);
    };
    if (a.classevents.size() != b.classevents.size()) return why("class stores");
    for (size_t i = 0; i < a.classevents.size(); i++)
        if (!sameevents(a.classevents[i], b.classevents[i])) return why("class stores");
    return true;
}

inline void TypeCheck::CheckSpecBodyOnce(FnSpec *spec, vector<Val> *argvals, Line callline,
                                         Call *call) {
    // In progress from here, so that an error before the body's check, an
    // extern's included, leaves it failed (Checkpoint).
    spec->inprogress = true;
    // A body is checked inside the call that first reaches it, so the native
    // stack holds one of these per call on the compile-time call path.
    if (StackLow()) {
        auto depth = 0;
        for (auto &f : frames) depth += f.sf && !f.isfunval;
        Error(callline, cat("compile-time call path too deep for the compiler's stack (",
                            depth, " nested calls)"));
    }
    auto sf = spec->sf;
    if (sf->isextern) { CheckExternSpec(spec); return; }
    spec->record.eventstart = storeevents.size();
    spec->envreads.clear();
    spec->openargs.clear();
    // A cycle's rounds keep the parameters' identity, as they keep the
    // class roots: the records name them.
    auto oldparams = std::move(spec->params);
    spec->params.clear();
    // The caller goes on from the body's exits, not from where its text ends:
    // it finds a variable outside the body assigned where every exit does,
    // maybe assigned where any may be (NoteExit), and narrowed as it was,
    // since a cached body is not checked again; what the body rebinds
    // reaches callers through ApplyCalleeRebinds. The body can only name the
    // variables of the frames it is nested in, and only assign those of them
    // unassigned here.
    vector<pair<VarDef *, TypeExpr *>> outernarrowed;
    vector<pair<VarDef *, bool>> outerassigned;
    BodyExits exits;
    auto lexframe = LexFrame(spec->lexparent, sf);
    EachNamedVar(lexframe, spec, [&](int i) {
        outernarrowed.push_back({ vars[i], vars[i]->narrowed });
        if (vars[i]->assigned) {
            outerassigned.push_back({ vars[i], vars[i]->maybeassigned });
            return;
        }
        exits.vars.push_back(vars[i]);
        exits.maybeonentry.push_back(vars[i]->maybeassigned);
    });
    if (linearused)
        EachNamedVar(lexframe, spec, [&](int i) {
            if (vars[i]->linear) exits.linearvars.push_back(vars[i]);
        });
    exits.lin.resize(exits.linearvars.size());
    exits.assigned.resize(exits.vars.size());
    exits.maybeassigned.resize(exits.vars.size());
    vector<pair<VarDef *, TypeExpr *>> outerglobals;
    for (auto v : narrowedglobals)
        if (v->narrowed) outerglobals.push_back({ v, v->narrowed });
    Frame f;
    f.sf = sf;
    f.spec = spec;
    f.lexspec = spec;
    f.lexframe = lexframe;
    if (f.lexframe >= 0)
        if (auto it = declsiteof.find({ spec->lexparent, sf }); it != declsiteof.end())
            f.decl = it->second;
    f.scopebase = (int)scopes.size();
    f.varbase = (int)vars.size();
    f.callline = callline;
    f.expansiontrace = ActiveExpansionTrace();
    f.exits = &exits;
    f.argvals = argvals;
    f.call = call;
    frames.push_back(f);
    auto fi = (int)frames.size() - 1;
    // The caller's body state is its own (BodyState): this body's loops run
    // their own passes and its warnings stand as soon as they are given,
    // and the call site replays this body's shrinks and growths against
    // the caller's statement and constructions from the summary.
    BodyScope bodyscope(*this);
    frames[fi].bodyidx = (int)outerbodies.size();
    auto savereach = reachable;
    DestScope ds(*this, Dest {});
    Saved<vector<Dest>> cds(callresultdsts, {});
    Saved<TypeExpr *> cdt(callresulttype, nullptr);
    // Statements have their own destinations. Returns name symbolic result
    // locations, whose relative-link requirements each caller validates;
    // result constness is inferred from the returns (§9.5).
    SlotScope ss(*this, false);
    FlagScope rs(inreturn, false);
    reachable = true;
    PushScope(SK_FN);
    // Parameters. For reference/slice parameters, a synthetic root
    // VarDef per call-site root class carries the caller-side depth; a
    // cycle's rounds keep them (FnSpec::classroots).
    auto &classroots = spec->classroots;
    auto nclasses = 0;
    for (auto &ra : spec->roots) nclasses = max(nclasses, ra.cls);
    for (auto &va : spec->views) nclasses = max(nclasses, va.cls);
    classroots.resize(nclasses + 1, nullptr);
    // Classes whose members are all references or slices rooted exactly.
    vector<bool> exactrefs(classroots.size(), true);
    vector<size_t> holders;   // The holder parameters with contents to record.
    for (size_t i = 0; i < sf->params.size(); i++) {
        auto &p = sf->params[i];
        auto pt = spec->argtypes[i];
        ValidateType(pt, sf->line, VT_PARAM);
        CheckDistinctParam(sf, i, pt);
        auto vd = NewVar(p.name, pt, p.line.line ? p.line : sf->line, p.isvar,
                         i < oldparams.size() ? oldparams[i] : nullptr);
        vd->isparam = true;
        vd->assigned = vd->maybeassigned = true;
        TrackLinear(vd);
        for (auto li : spec->litparams) if (li == (int)i) vd->unsized = true;
        if (IsRefOrSlice(pt)) {
            auto &ra = spec->roots[i];
            if (ra.unknown) {
                // Nowhere yet: no rule reads it. Or only where the cycle's
                // back edges point it, as the round before found.
                if (spec->prev && i < spec->prev->given.size() && !spec->prev->given[i].None())
                    vd->ref.TakeAlts(spec->prev->given[i]);
                else
                    vd->ref.SetUnknown();
            } else if (ra.cls == 0) {
                vd->ref.Set(nullptr, true);  // Static data.
            } else {
                if (!classroots[ra.cls]) {
                    auto rv = ast.NewVarDef();
                    rv->name = p.name;
                    rv->depth = ra.depth;
                    rv->classfrom = argvals ? (*argvals)[i].Root() : nullptr;
                    if (pt->kind == TY_REF) rv->classpointee = pt->ref->sub;
                    rv->poolclass = true;
                    rv->classpool = ra.pool;
                    rv->growshrink = ra.growshrink;
                    rv->gsvia = ra.gsvia;
                    rv->gselems = ra.gselems;
                    rv->onearray = ra.onearray;
                    classroots[ra.cls] = rv;
                }
                ReachedThroughRefs(pt, classroots[ra.cls]->classreach);
                // Members of one class share a root, so they agree on the
                // pool; a member that names none settles it for all.
                if (!ra.pool) classroots[ra.cls]->classpool = nullptr;
                // A pool class holds only references to resizable-class
                // values; a slice or a reference to anything smaller may
                // point at a cycle function's own storage.
                if (pt->kind != TY_REF ||
                    (ClassOf(pt->ref->sub) != SC_RESIZABLE &&
                     !(ClassOf(pt->ref->sub) == SC_ROOT && NeedsCycleStack(pt->ref->sub))) ||
                    !ra.exact)
                    classroots[ra.cls]->poolclass = false;
                if (!ra.exact) exactrefs[ra.cls] = false;
                // Every member of a class points into one root's storage
                // (see GetOrCreateSpec), so within this body the class names
                // that storage. Whether it is the array some *other* class names is a
                // different question, and only ra.exact answers it.
                vd->ref.Set(classroots[ra.cls], true, nullptr, ra.slotread);
                if (ra.byteview) NoteByteViewIn(classroots[ra.cls], false);
                for (auto field : ra.bytefields)
                    NoteByteViewIn(RootComponent(classroots[ra.cls], pt->ref->sub, field), false);
            }
            vd->refrootknown = true;
            vd->ref.writable = ra.writable;
            vd->ref.reusable = ra.reusable;
            vd->ref.byteview = ra.byteview;
        } else if (HoldsPlainRef(pt)) {
            // A holder parameter: its contents are bounded by the class
            // root its call sites agreed on, and are that array exactly only
            // where they agreed its references all point into one
            // (RootArg::heldexact).
            auto &ra = spec->roots[i];
            if (ra.unknown) {
                // Its contents point nowhere yet: no rule reads them.
                vd->ref.Clear();
                vd->refrootknown = true;
                vd->contents.SetUnknown();
                spec->params.push_back(vd);
                continue;
            }
            VarDef *cr = nullptr;
            if (ra.cls != 0) {
                if (!classroots[ra.cls]) {
                    auto rv = ast.NewVarDef();
                    rv->name = p.name;
                    rv->depth = ra.depth;
                    rv->classfrom = argvals ? HolderRootOf((*argvals)[i]) : nullptr;
                    rv->growshrink = ra.growshrink;
                    rv->gsvia = ra.gsvia;
                    rv->gselems = ra.gselems;
                    rv->onearray = ra.onearray;
                    classroots[ra.cls] = rv;
                }
                classroots[ra.cls]->poolclass = false;
                ReachedThroughRefs(pt, classroots[ra.cls]->classreach);
                exactrefs[ra.cls] = false;
                cr = classroots[ra.cls];
            }
            if (ra.byteview) {
                NoteByteViewIn(vd, false);
                // A field reached through a stored root reference takes its
                // mark from the class the holder leads to (ByteViewIn).
                NoteByteViewIn(cr, false);
            }
            // A returned holder maps back at the call site through it, and a
            // read-back out of the parameter, or out of anything its contents
            // were copied into, is bounded by it (RootCandidates).
            vd->ref.Set(cr, ra.heldexact);
            vd->refrootknown = true;
            holders.push_back(i);
        }
        spec->params.push_back(vd);
    }
    for (size_t i = 0; i < spec->roots.size(); i++) {
        auto &ra = spec->roots[i];
        if (ra.ownerparam < 0) continue;
        auto parent = spec->params[ra.ownerparam]->ref.Root();
        auto t = spec->argtypes[ra.ownerparam]->ref->sub;
        auto component = RootComponent(parent, t, ra.ownerfield);
        auto old = classroots[ra.cls];
        classroots[ra.cls] = component;
        if (old->contentbyteview) NoteByteViewIn(component, false);
        for (auto p : spec->params)
            for (auto &a : p->ref.alts) if (a.root == old) a.root = component;
    }
    // A holder's contents are whatever the call site's value pointed at:
    // bounded by its class root, as an event of its own. They are recorded
    // once the classes are final: the loop above replaces the class of a
    // view into an owner parameter's field by that field's component.
    for (auto i : holders) {
        auto vd = spec->params[i];
        auto &ra = spec->roots[i];
        Roots held;
        held.Set(vd->ref.Root(), ra.heldexact, nullptr, ra.slotread);
        auto stored = vd->storedinto;
        auto first = storeevents.size();
        RecordStore(vd, held, ra.byteview, nullptr);
        vd->storedinto = stored;
        if (!ra.heldexact)
            for (auto k = first; k < storeevents.size(); k++) storeevents[k].incoming = true;
    }
    // A view's contents are a variable of the body, outside its loops.
    // Loads and stores through any alias see this binding or holder record;
    // loops feed stores back, and each check starts the view afresh.
    set<VarDef *> heldset;
    for (size_t i = 0; i < sf->params.size() && i < spec->views.size(); i++) {
        auto &va = spec->views[i];
        if (va.cls < 0) continue;
        auto pt = spec->argtypes[i];
        auto vd = spec->params[i];
        VarDef *vr = nullptr;
        if (va.cls > 0) {
            auto &rv = classroots[va.cls];
            if (!rv) {
                rv = ast.NewVarDef();
                rv->name = sf->params[i].name;
                rv->depth = va.depth;
                rv->classfrom = argvals ? (*argvals)[i].held.Root() : nullptr;
                rv->classpool = va.pool;
                rv->growshrink = va.growshrink;
                rv->gsvia = va.gsvia;
                rv->gselems = va.gselems;
            }
            ReachedThroughRefs(pt->ref->sub, rv->classreach);
            rv->poolclass = false;
            if (!va.pool) rv->classpool = nullptr;
            if (va.byteview) NoteByteViewIn(rv, false);
            if (pt->ref->sub->kind == TY_SLICE || !va.heldexact)
                exactrefs[va.cls] = false;
            vr = rv;
        }
        auto slot = vd->ref.Root();
        if (!slot || !heldset.insert(slot).second) continue;
        auto holder = pt->ref->sub->kind != TY_SLICE;
        auto &saved = holder ? slot->heldholder : slot->heldslice;
        auto h = saved;
        if (h) *h = VarDef {};
        else h = saved = ast.NewVarDef();
        h->viewof = slot;
        h->name = sf->params[i].name;
        h->type = pt->ref->sub;
        h->line = sf->line;
        h->depth = vd->depth;
        h->ownerspec = spec;
        h->assigned = true;
        h->refrootknown = true;
        if (holder) {
            if (va.unknown) h->contents.SetUnknown();
            else h->contents.Set(vr, va.heldexact);
            if (va.byteview) NoteByteViewIn(h, false);
            continue;
        }
        if (va.unknown) h->ref.SetUnknown();
        else h->ref.Set(vr, true, nullptr, va.slotread);
        h->ref.writable = va.writable;
        h->ref.reusable = va.reusable;
        h->ref.byteview = va.byteview;
        h->ref.freshview = va.byteview;
    }
    // A class whose arguments were each read through one parameter class,
    // a pool class or one threaded exactly, points into the storage that
    // class leads to, outside the cycle, as long as it stays so (§7.8). So
    // does one whose arguments each point at or into a variable, which
    // ThreadStorable asks whether it is outside every cycle; a holder
    // parameter's class is what its argument's references point at.
    auto readthrough = [&](size_t k) {
        if (!argvals) return false;
        auto any = false;
        for (size_t i = 0; i < sf->params.size() && i < argvals->size(); i++) {
            if (i < spec->views.size() && spec->views[i].cls == (int)k) return false;
            if (spec->roots[i].cls != (int)k) continue;
            auto holder = !IsRefOrSlice(spec->argtypes[i]);
            auto av = holder ? ContentsOf((*argvals)[i]) : (*argvals)[i].AsRoots();
            if (av.unknown || av.alts.size() != 1 || (av.alts[0].exact && !holder))
                return false;
            auto r = av.alts[0].root;
            if (!r) return false;
            if (!r->classfrom) {
                if (IsClassRoot(r)) return false;
            } else if (!r->poolclass) {
                auto it = threadedclasses.find(r);
                if (it == threadedclasses.end() || it->second.broken || it->second.bounded)
                    return false;
            }
            any = true;
        }
        return any;
    };
    for (size_t k = 1; !spec->rounds && k < classroots.size(); k++) {
        if (!classroots[k] || classroots[k]->poolclass) continue;
        if (exactrefs[k]) {
            NoteThreadedClass(classroots[k]);
        } else if (readthrough(k)) {
            NoteThreadedClass(classroots[k]);
            if (auto it = threadedclasses.find(classroots[k]); it != threadedclasses.end())
                it->second.bounded = true;
        }
    }
    if (sf->coro) BeginCoroSpec(spec, callline);
    if (sf->has_rets && !spec->retsknown) {
        for (auto rt : sf->rets) {
            auto ct = Subst(rt);
            // A result is a value, which is never relative (§3.9): written so,
            // it is an error, and one a type argument makes relative is the
            // plain reference a load of it gives.
            if (IsRelRef(rt))
                Error(sf->line, cat("function ", sf->name, " cannot return ", TypeStr(ct),
                                    ": a result is a value, never a relative reference "
                                    "(§3.9); return ", TypeStr(LoadType(ct)),
                                    ", which a relative slot receiving it encodes"));
            ct = ValueType(ct);
            ValidateType(ct, sf->line, VT_RET);
            spec->rets.push_back(ct);
        }
        spec->retsknown = true;
    }
    if (sf->promise && spec->promises.empty()) CheckPromise(spec);
    // A cycle's later rounds check the same clone again, as a loop's passes
    // do a body: what a round rewrote in it (an inserted &, a function value
    // an argument yielded) is what the next round reads, and the function
    // values written in it keep their identity, which specialization keys
    // carry (FnValBind).
    if (!spec->body) {
        spec->body = (Block *)sf->body->Clone(ast);
        if (sf->coro) CoroPrologue(spec);
    }
    // A body the parser lost a statement of, or that holds an incomplete
    // `.` (SFunction::broken), is checked up to there, which ends it as
    // every path returning would (Abandoned, CheckStmts, IncompleteDot):
    // what the check had opened by then is closed again, and the call is
    // checked against the signature alone, with results rooted nowhere a
    // rule reads (Roots::unknown), the most permissive.
    auto abandoned = false;
    {
        auto nscopes = scopes.size(), nvars = vars.size(), nlocalfns = localfns.size();
        auto ntypechain = typechain.size(), nlater = laterpointees.size();
        auto building = typesbuilding;
        auto wasrecursing = recursing;
        auto savefit = fitnode;
        try {
            // The body: statements plus a value-producing tail (treated
            // exactly like `return tail`). A tail that produces on no path
            // is a statement instead, so a void function may end in one.
            BlockScope bs(*this, spec->body);
            CheckStmts(spec->body);
            if (spec->body->tail) {
                auto tail = spec->body->tail;
                auto asvalue = !(spec->retsknown && spec->rets.empty());
                if (IsValuelessTail(tail)) asvalue = false;
                if (!asvalue) {
                    CheckStmtExpr(tail);
                    if (reachable && spec->retsknown && !spec->rets.empty())
                        Error(tail, cat("function ", sf->name, " must return value(s)"));
                } else {
                    auto expected = spec->retsknown && spec->rets.size() == 1 ? spec->rets[0]
                                                                              : nullptr;
                    Val tv;
                    {
                        FlagScope ret(inreturn, true);
                        RetValScope rv(*this, spec->body->tail);
                        DestScope rd(*this, ResultDest(spec));
                        Saved<Node *> mn(multidestnode, spec->body->tail);
                        vector<Dest> dests;
                        for (size_t i = 0; i < max<size_t>(1, spec->rets.size()); i++)
                            dests.push_back(ResultDest(spec, (int)i));
                        Saved<vector<Dest>> md(multidests, std::move(dests));
                        tv = spec->retsknown ? CheckValue(spec->body->tail, expected)
                                             : CheckInferredResult(spec->body->tail, spec);
                    }
                    tail = spec->body->tail;
                    if (reachable) {
                        if (tv.type->kind == TY_VOID) {
                            if (spec->retsknown && !spec->rets.empty())
                                Error(tail, cat("function ", sf->name, " must return value(s)"));
                        } else {
                            vector<Val> vals = { tv };
                            RecordReturn(spec, vals, tail);
                            // The tail is the body's return: its exit.
                            RequireLinearConsumed(frames[fi].varbase, tail,
                                                  "the end of the function",
                                                  sf->trusted ? spec : nullptr);
                            RunLinearClaims(frames[fi].scopebase);
                            NoteExit(fi);
                            reachable = false;
                        }
                    }
                }
            }
        } catch (Abandoned &) {
            if (!sf->broken) throw;
            abandoned = true;
            frames.resize(fi + 1);
            scopes.resize(nscopes);
            vars.resize(nvars);
            localfns.resize(nlocalfns);
            typechain.resize(ntypechain);
            laterpointees.resize(nlater);
            typesbuilding = building;
            recursing = std::move(wasrecursing);
            fitnode = savefit;
            reachable = false;
        }
    }
    if (abandoned) {
        exits.reached = true;
        spec->record.retroots.resize(spec->rets.size());
        for (auto &rr : spec->record.retroots) {
            rr.alts.SetUnknown();
            rr.writable = true;
            rr.set = true;
        }
    } else if (reachable) {
        RequireLinearConsumed(frames[fi].varbase, nullptr, "the end of the function",
                              sf->trusted ? spec : nullptr);
        RunLinearClaims(frames[fi].scopebase);
        NoteExit(fi);
        if (spec->retsknown && !spec->rets.empty())
            Error(sf->body, cat("function ", sf->name,
                                " can fall off the end without returning value(s)"));
    }
    // A coroutine that never yields a value: a resume says whether it yielded.
    if (sf->coro && spec->rets.empty()) spec->rets = { ast.booltype };
    spec->retsknown = true;   // Where no return settled them: none, void.
    if (!abandoned) {
        ResultLocals(spec, frames[fi]);
        NamedResultCopyWarning(spec);
        CheckNamedResultUses(spec);
    }
    PopScope();
    frames.pop_back();
    for (auto [v, n] : outernarrowed) v->narrowed = n;
    for (auto v : narrowedglobals) v->narrowed = nullptr;
    for (auto [v, n] : outerglobals) v->narrowed = n;
    // Where the body's text ends no path may reach, as after an if whose
    // branches both return, a variable holds every fact and may be assigned
    // on no path; one the body found assigned is still as it was.
    for (auto [v, m] : outerassigned) v->maybeassigned = m;
    // A body whose exits all leave callers further out, or none at all, is
    // never returned from, and leaves them as its end did.
    if (exits.reached) {
        for (size_t i = 0; i < exits.vars.size(); i++) {
            exits.vars[i]->assigned = exits.assigned[i];
            exits.vars[i]->maybeassigned = exits.maybeassigned[i];
        }
        for (size_t i = 0; i < exits.linearvars.size(); i++)
            exits.linearvars[i]->lin = exits.lin[i];
    }
    spec->record.mayreturn = exits.reached;
    reachable = savereach;
    RecordEnvExits(spec);
    spec->inprogress = false;
    spec->record.eventend = storeevents.size();
    spec->record.bodyevents.clear();
    for (auto i = spec->record.eventstart; i < storeevents.size(); i++) {
        auto &e = storeevents[i];
        spec->record.bodyevents.push_back({ e.container, e.root, e.src, e.exact, e.classread });
    }
    spec->rounds++;
}

// The `ensures` clause of spec's function (§7.18), checked among its
// parameters, with its results under the names the signature gives them.
inline void TypeCheck::CheckPromise(FnSpec *spec) {
    auto sf = spec->sf;
    PushScope(SK_BLOCK);
    spec->results.clear();
    for (size_t i = 0; i < spec->rets.size(); i++) {
        auto name = sf->ResultNameOf(i);
        spec->results.push_back(name.empty() ? nullptr
                                             : NewVar(name, spec->rets[i], sf->retnames[i].line, false));
        if (auto v = spec->results.back()) v->isresult = v->assigned = v->maybeassigned = true;
    }
    EachConjunct(sf->promise, [&](Node *written) {
        auto req = ast.NewRequirement({ sf, written });
        auto cond = written->Clone(ast);
        CheckCond(cond);
        CheckRequirement(req, cond, spec);
        spec->promises.push_back({ req, cond });
    });
    PopScope();
}

// A local a function returns is built at the result's destination, so that
// returning it costs nothing (§7.3), unless another return stands in the way
// (NamedResultOf): then it is built on a stack of its own and copied, which
// may be a large copy nothing in the source shows.
inline void TypeCheck::NamedResultCopyWarning(FnSpec *spec) {
    for (size_t j = 0; j < spec->rets.size(); j++) {
        if (ClassOf(spec->rets[j]) == SC_FIXED) continue;
        NamedResultStop ns;
        if (goose::NamedResultOf(spec->body, spec->sf, spec->rets.size(), j, &ns) || !ns.at)
            continue;
        Warn(ns.at, cat("`", ns.local->name, "` is copied on return rather than built where the ",
                        "result goes: ", ns.why, " (§7.3)"));
    }
}

// The by-value holder parameter a returned holder value is, read as it was
// passed: nothing but its binding stored into it, in this round or an
// earlier one, whose checks a later round may reuse. -1 for anything else.
inline int TypeCheck::HeldParam(FnSpec *spec, const Val &v) {
    auto x = v.holderfrom;
    if (!x || !x->type || IsRefOrSlice(x->type) || x->storedinto) return -1;
    auto p = find(spec->params.begin(), spec->params.end(), x) - spec->params.begin();
    return p < (ptrdiff_t)spec->params.size() ? (int)p : -1;
}

// Shared by `return` statements and body tails: agree the values with
// the target's return types (setting them on first sight), and record
// reference roots for the caller to map (§9.2).
inline void TypeCheck::RecordReturn(FnSpec *tspec, vector<Val> &vals, Node *at) {
    // A single call forwards all its return values.
    vector<TypeExpr *> types;
    for (auto &v : vals) {
        if (v.type == fntype) Error(at, "function values cannot be returned (§7.6)");
        types.push_back(v.type);
    }
    // The result type this return meets may be a reference another one
    // inferred, where none is written.
    auto inferredearlier = tspec->retsknown && tspec->sf && !tspec->sf->has_rets;
    if (!tspec->retsknown) {
        for (auto &v : vals) {
            if (v.type->kind == TY_VOID)
                Error(at, "cannot return a valueless expression");
            tspec->rets.push_back(v.type);
        }
        tspec->retsknown = true;
        if (tspec->incycle) NoInferredRefResult(tspec, at->line);
    } else {
        if (vals.size() != tspec->rets.size())
            Error(at, cat("returning ", (int64_t)vals.size(), " value(s), function ",
                          tspec->sf ? tspec->sf->name : string_view("?"), " has ",
                          (int64_t)tspec->rets.size()));
    }
    if (tspec->record.retroots.size() < tspec->rets.size())
        tspec->record.retroots.resize(tspec->rets.size());
    for (size_t i = 0; i < vals.size(); i++) {
        auto rt = tspec->rets[i];
        auto isrs = IsRefOrSlice(rt);
        auto holder = !isrs && HoldsPlainRef(rt);
        if (!isrs && !holder) continue;
        // A null return names no root: it agrees with every other return.
        if (vals[i].isnull) continue;
        // A holder value's contents must outlive the caller like a
        // returned reference would. What the result promises its callers is
        // about that same pointee: a holder variable's own storage is exact,
        // its contents may not be.
        Roots roots = holder ? ContentsOf(vals[i]) : vals[i].AsRoots();
        // What a caller gets is the value, not the container of this
        // activation it was read out of, which a cycle's next round would
        // take for its own (RecordStore).
        for (auto &a : roots.alts) a.from = nullptr;
        auto &rr = tspec->record.retroots[i];
        for (auto &a : roots.alts) {
            auto root = a.root;
            // Anything whose storage the callee's frame owns dies on return;
            // reference parameters' pointee roots are synthetic per-class
            // VarDefs (no ownerspec), so they pass and map at the call site.
            if (root && root->ownerspec == tspec)
                Error(at, cat("returning a reference rooted in ", root->name,
                              ", which dies with this function (§9.2)",
                              inferredearlier ? cat("; the result type ", TypeStr(rt),
                                                    " is inferred from an earlier return")
                                              : string()));
            if (IsTemp(root))
                Error(at, "returning a reference into a temporary");
        }
        // A result may come from any return: every root one gives is kept,
        // with the guarantees that hold on all paths to it.
        auto held = holder ? HeldParam(tspec, vals[i]) : -1;
        rr.heldparam = !rr.set || rr.heldparam == held ? held : -1;
        rr.alts.Add(roots);
        rr.writable = rr.writable && vals[i].writable;
        rr.byteview = rr.byteview || vals[i].byteview;
        rr.freshview = rr.freshview || (isrs && vals[i].freshview);
        rr.set = true;
    }
}

// One root a result may have, as this call sees it: a parameter's class root
// maps back to the argument's roots, a view's to the slice its argument's
// slot held (Val::held), as bounds where the class only bounds the result
// (Bounds) -- at a back edge, which reuses the body whatever it
// passes (§7.8), to every argument the class's parameters get, merged;
// anything else is itself. A view the storage of the parameter's class held
// is one the storage an argument names exactly holds, which for a class of
// the caller's is a view that class's storage held (RootAlt::classread).
// `stored`: the callee's stores are the caller's by now (ApplyCalleeStores),
// so where that storage is a holder of the activation's, its record says
// which views it held at any time in the call (HeldViewsAt).
inline Val TypeCheck::RetAltVal(FnSpec *spec, const RootAlt &alt, vector<Val> &argvals,
                                TypeExpr *t, Node *at, bool stored) {
    Val m;
    m.type = t;
    m.Set(alt.root, alt.exact, alt.from, alt.slotread);
    m.alts[0].classread = alt.classread;
    m.alts[0].projected = alt.projected;
    m.writable = true;
    if (!alt.root || alt.root->isglobal || alt.root->ownerspec) return m;
    auto v = m;
    auto first = true;
    for (size_t p = 0; p < spec->params.size() && p < argvals.size(); p++) {
        auto view = ProjectedFrom(alt.root, ViewClassOf(spec, p));
        if (!ProjectedFrom(alt.root, ParamClass(spec, p)) && !view) continue;
        auto &a = argvals[p];
        auto x = m;
        auto base = view ? ViewClassOf(spec, p) : ParamClass(spec, p);
        auto ar = ProjectClass(alt.root, base,
                               view ? a.held.AsRoots() : ClassArgRoots(spec->argtypes[p], a));
        x.TakeAlts(alt.exact ? ar : Bounds(ar));
        // A projection reached through a link identifies the field of
        // some owner, even if the argument names one exact owner.
        if (!alt.exact && alt.projected)
            for (size_t k = 0; k < x.alts.size(); k++) {
                auto &r = ar.alts[k];
                x.alts[k].projected = r.projected || (r.exact && r.root && r.root->componentbase);
            }
        for (auto &xa : x.alts) xa.slotread = alt.slotread && xa.slotread;
        if (alt.classread)
            for (size_t k = 0; k < x.alts.size(); k++)
                x.alts[k].classread = ar.alts[k].exact && IsClassRoot(ar.alts[k].root);
        if (stored && alt.classread) {
            Roots views;
            views.unknown = x.unknown;
            for (size_t k = 0; k < x.alts.size(); k++)
                if (!HeldViewsAt(ar.alts[k], t, views)) views.Add(x.alts[k]);
            x.TakeAlts(views);
        }
        // A result the callee loaded out of storage is as writable as the
        // slots it came out of, not as the path to the argument (§9.5), and
        // the callee's record says how writable that is (RetRoot::writable).
        // That it is a byte view may be on record only here.
        auto loaded = !alt.exact;
        x.byteview = loaded && (alt.classread ? ReachesU8(t) && HoldsByteView(ar, t)
                                              : LeadsToByteView(ar, t));
        // The argument itself, or a view of it, where the result is no load
        // out of a slot.
        x.freshview = (view ? a.held.freshview : IsRefOrSlice(spec->argtypes[p]) && a.freshview) &&
                      !alt.slotread;
        x.writable = loaded || (view ? a.held.writable : a.writable);
        v = first ? x : MergeVals(v, true, x, true, at, true);
        first = false;
        if (!spec->inprogress) break;
    }
    return v;
}

inline Val TypeCheck::CallResult(Call *c, FnSpec *spec, vector<Val> &argvals) {
    c->rettypes = spec->rets;
    lastcallrets.clear();
    // The record read: the callee's own, or a back edge's the round before's
    // (RecordOf) -- none in a cycle's first round, whose result then points
    // nowhere yet.
    auto rec = RecordOf(spec);
    for (size_t i = 0; i < spec->rets.size(); i++) {
        Val v;
        v.type = spec->rets[i];
        auto holder = !IsRefOrSlice(v.type) && HoldsPlainRef(v.type);
        if (IsRefOrSlice(v.type) || holder) {
            RetRoot none;
            auto &ri = rec && i < rec->retroots.size() ? rec->retroots[i] : none;
            auto backedge = spec->inprogress;
            // The stores of a cycle's members are on record only once its
            // rounds settle.
            auto recursive = backedge || spec->incycle || spec->sf->isrec;
            if (holder && !backedge && ri.heldparam >= 0 &&
                       ri.heldparam < (int)argvals.size()) {
                // The holder argument handed back: what it held, each where it
                // came from, rather than what the parameter's class bounds.
                v.TakeAlts(ContentsOf(argvals[(size_t)ri.heldparam]));
                v.writable = ri.writable;
            } else {
                // Each root a return gives, merged as branches are (§9.2).
                auto first = true;
                for (auto &alt : ri.alts.alts) {
                    auto m = RetAltVal(spec, alt, argvals, v.type, c, !recursive);
                    v = first ? m : MergeVals(v, true, m, true, c, true);
                    first = false;
                }
                if (first) {
                    // No root yet: a first round's back edge, a record built
                    // on one (Roots::unknown), or returns that only ever
                    // give null.
                    if (!rec || ri.alts.unknown) v.SetUnknown();
                    v.writable = true;
                }
                v.writable = v.writable && ri.writable;
                ParCallResult(spec, ri.alts, argvals, v, c);
            }
            NoteOuterLoads(v);
            v.writable = v.writable && !v.type->cq;
            // A back edge's returns are not all known yet: any u8 view the
            // result holds, directly or inside a holder, may be a byte view.
            auto u8view = false;
            if (backedge) {
                vector<TypeExpr *> ps;
                if (holder) RefPointees(v.type, ps); else ps.push_back(PointeeOf(v.type));
                for (auto pt : ps) u8view |= pt && IsU8(pt);
            }
            v.byteview = v.byteview || ri.byteview || u8view;
            // A byte view a holder holds was stored there (Prov::freshview).
            v.freshview = !holder && (v.freshview || ri.freshview || u8view);
            // A slot read, or a view a class's storage held, where every
            // return is one, as MergeVals keeps them, and a holder's contents
            // where every return's are; a back edge's returns are not all
            // checked yet.
            if (backedge) v.ClearReads();
            if (holder) {
                // The bound travels as the holder root; the value itself is
                // a temporary.
                v.contents = v;
                v.holderset = true;
                v.Set(TempRoot(), false);
                v.writable = false;
            }
        } else {
            v.Set(TempRoot(), false);
            v.writable = false;
        }
        lastcallrets.push_back(v);
    }
    if (spec->rets.empty()) return VoidVal();
    return lastcallrets[0];
}

// A return out of a function value's body leaves the calls between its frame
// and the target's, frame tf, and gives the target what returning out of
// each in turn would: where it is rooted at a call's parameter classes, it
// points where that call's arguments did, as the call's own result would
// (RetAltVal), and a variable of the call, the body's own locals among them,
// dies with it. What is left is rooted where the target names it, which the
// target's calls map in turn (RecordReturn). What the target's record gets is
// then this call's, as what ApplyCalleeStores maps in place is: another call
// reusing the check -- a later pass of a loop, a later round of a cycle the
// target is in, which records its returns anew -- would give it nothing.
inline void TypeCheck::ReturnThroughCalls(Val &v, int tf, Return *r) {
    auto isrs = IsRefOrSlice(v.type);
    if (!isrs && !HoldsPlainRef(v.type)) return;
    Val mapped;
    mapped.type = v.type;
    mapped.TakeAlts(isrs ? v.AsRoots() : ContentsOf(v));
    mapped.writable = true;
    for (auto k = (int)frames.size() - 1; k > tf; k--) {
        auto s = frames[k].spec;
        if (frames[k].isfunval || !s || s == frames[tf].spec) continue;
        s->storesout = true;
        auto classof = [&](const RootAlt &a) {
            auto r = a.root;
            while (r && r->componentowner) r = r->componentowner;
            return r && find(s->classroots.begin(), s->classroots.end(), r) !=
                            s->classroots.end();
        };
        for (auto &a : mapped.alts)
            if (a.root && a.root->ownerspec == s)
                Error(r, cat("returning a reference rooted in ", a.root->name,
                             ", which dies with the call of ", s->sf->name,
                             " that this return leaves (§7.9)"));
        if (!mapped.Any(classof)) continue;
        // Only the entry call's arguments map a return out of a recursive
        // cycle, so a class a call back into it may pass storage they do not
        // name (ThreadedElsewhere) is not returned out of it.
        if (s->incycle || s->sf->isrec)
            for (auto &a : mapped.alts) {
                auto c = a.root;
                while (c && c->componentowner) c = c->componentowner;
                if (!classof(a) || !ThreadedElsewhere(c)) continue;
                auto it = threadedclasses.find(c);
                Error(r, cat("returning a reference rooted at parameter ", c->name, " of ",
                             s->sf->name, " out of its recursive cycle, whose calls back "
                             "into it may pass it other storage (§7.8)",
                             it != threadedclasses.end() && !it->second.why.empty()
                                 ? cat(": ", it->second.why) : string()));
            }
        Val out;
        auto first = true;
        for (auto &a : mapped.alts) {
            Val m;
            if (classof(a) && frames[k].argvals) {
                m = RetAltVal(s, a, *frames[k].argvals, mapped.type, r);
            } else {
                m.type = mapped.type;
                m.alts.push_back(a);
                m.writable = true;
            }
            out = first ? m : MergeVals(out, true, m, true, r, true);
            first = false;
        }
        if (auto left = find_if(out.alts.begin(), out.alts.end(), classof); left != out.alts.end())
            Error(r, cat("returning a reference rooted at parameter ", left->root->name, " of ",
                         s->sf->name, ", whose call this return leaves (§7.9)"));
        out.unknown = out.unknown || mapped.unknown;
        out.writable = out.writable && mapped.writable;
        out.byteview = out.byteview || mapped.byteview;
        out.freshview = out.freshview || mapped.freshview;
        mapped = out;
    }
    v.byteview = v.byteview || mapped.byteview;
    if (!isrs) {
        v.contents = mapped.AsRoots();
        v.holderset = true;
        return;
    }
    v.TakeAlts(mapped);
    v.writable = v.writable && mapped.writable;
    v.freshview = v.freshview || mapped.freshview;
}

inline void TypeCheck::CheckReturn(Return *r) {
    if (frames.back().isdefault) Error(r, "return outside of a function");
    if (auto pb = CurParBody())
        Error(r, cat("return cannot leave the body of a ", ParName(pb->loop), ": its iterations "
                     "are independent of one another (§11.3); write a per-iteration element "
                     "instead"));
    // Which function does this exit? `from f` names one on the current
    // compile-time path; a plain return inside a function value exits the
    // lexically enclosing named function (§7.6, §7.9).
    auto tf = -1;
    vector<SFunction *> targets;
    if (!r->from.empty()) {
        // `f` resolves in this function's definition context: a nested
        // function in scope, else the overload set the name reaches from
        // here (spec §11.1). The target is the innermost
        // enclosing call of any of those declarations, so an unrelated
        // function sharing the leaf name cannot catch the return.
        FnSpec *env = nullptr;
        targets = LookupLocalFns(r->from, env);
        if (targets.empty()) targets = ast.LookupFunctions(r->from, r->ns);
        if (targets.empty()) Error(r, cat("return from ", r->from, ": unknown function"));
        for (auto i = (int)frames.size() - 1; i >= 1 && tf < 0; i--) {
            if (frames[i].isfunval || !frames[i].sf) continue;
            for (auto t : targets) if (frames[i].sf == t) tf = i;
        }
        if (tf < 0 && !uncalled)
            Error(r, cat("return from ", r->from, ": no enclosing call of ", r->from,
                         " on this compile-time call path"));
        if (tf < 0) {
            // What the target returns is not known before there is a call of
            // it, so neither is what the values here have to be. The null
            // target matches no call, so a call path with one of it checks
            // this body anew (GetOrCreateSpec).
            FnSpec::Need need { nullptr, &*fnsets.insert(targets).first };
            for (auto &f : frames) AddNeed(f.spec, need);
            r->vals.clear();
            reachable = false;
            return;
        }
    } else if (frames.back().isfunval) {
        // One written in a global initializer or a default has none.
        auto named = NamedSpec(frames.back().lexspec);
        if (!named) Error(r, "return outside of a function");
        tf = FrameOfSpec(named);
        if (tf < 0) Error(r, "cannot resolve the enclosing function of this value");
    } else {
        tf = (int)frames.size() - 1;
        if (!frames[tf].sf) Error(r, "return outside of a function");
    }
    // A return written in a defer body, or in a function value written in or
    // called from one, would leave the body (§6.6), whichever function it exits.
    auto leavesdefer = InDeferBody();
    if (!leavesdefer && frames.back().isfunval && tf + 1 < (int)frames.size())
        for (auto i = frames[tf + 1].scopebase; i < (int)scopes.size(); i++)
            if (scopes[i].kind == SK_DEFER) leavesdefer = true;
    if (deferbodies && leavesdefer) Error(r, "return cannot leave a defer body (§6.6)");
    if (frames[tf].sf->coro && frames[tf].spec && frames[tf].spec->coro) {
        CheckCoroReturn(r, tf);
        return;
    }
    if (frames[tf].sf->promise && tf + 1 < (int)frames.size())
        Error(r, cat("this return leaves ", frames[tf].sf->name, " from inside ",
                     frames.back().isfunval ? "a block it passes" : "a function it calls",
                     ", where what its ensures clause says is not proven (§7.18)"));
    auto tspec = frames[tf].spec;
    r->target = frames[tf].sf;
    r->targetspec = tspec;
    if (targets.empty()) targets.push_back(r->target);
    FnSpec::Need need { tspec, &*fnsets.insert(targets).first };
    for (auto i = tf + 1; i < (int)frames.size(); i++) AddNeed(frames[i].spec, need);
    // Values.
    vector<Val> vals;
    auto expectone = [&](size_t i) -> TypeExpr * {
        return tspec->retsknown && i < tspec->rets.size() ? tspec->rets[i] : nullptr;
    };
    SlotScope ss(*this, false);   // A result's constness is the returns' (§9.5).
    {
        FlagScope rs(inreturn, true);
        if (r->vals.size() == 1) {
            auto one = tspec->retsknown && tspec->rets.size() == 1 ? tspec->rets[0] : nullptr;
            Val v;
            {
                RetValScope rv(*this, tf == (int)frames.size() - 1 ? r->vals[0] : nullptr);
                DestScope rd(*this, ResultDest(tspec));
                Saved<Node *> mn(multidestnode, r->vals[0]);
                vector<Dest> dests;
                for (size_t i = 0; i < max<size_t>(1, tspec->rets.size()); i++)
                    dests.push_back(ResultDest(tspec, (int)i));
                Saved<vector<Dest>> md(multidests, std::move(dests));
                v = tspec->retsknown ? CheckValue(r->vals[0], one)
                                     : CheckInferredResult(r->vals[0], tspec);
            }
            if (auto call = Is<Call>(r->vals[0]); call && call->rettypes.size() > 1) {
                vals = lastcallrets;  // Forward a multi-value call.
                // Each value meets its return type as a value of its own
                // would; codegen converts the ones that adapt.
                if (tspec->retsknown && vals.size() == tspec->rets.size()) {
                    for (size_t i = 0; i < vals.size(); i++) {
                        auto rt = tspec->rets[i];
                        RequireCopyable(vals[i], r->vals[0], rt);
                        // A decayed reference result is a copy of its
                        // pointee (NoRelRefCopy), as a binding's is.
                        if (!KeepsRef(vals[i], rt)) {
                            vals[i] = DecayRef(vals[i]);
                            NoRelRefCopy(r->vals[0], rt, i);
                        }
                        MustFit(vals[i], r->vals[0], rt);
                    }
                }
            } else {
                if (v.type->kind == TY_VOID) Error(r, "cannot return a valueless expression");
                vals.push_back(v);
            }
        } else {
            for (size_t i = 0; i < r->vals.size(); i++) {
                DestScope rd(*this, ResultDest(tspec, (int)i));
                auto v = tspec->retsknown ? CheckValue(r->vals[i], expectone(i))
                                          : CheckInferredResult(r->vals[i], tspec);
                if (v.type->kind == TY_VOID) Error(r, "cannot return a valueless expression");
                vals.push_back(v);
            }
        }
    }
    if (vals.empty() && tspec->retsknown && !tspec->rets.empty())
        Error(r, cat("function ", frames[tf].sf->name, " must return value(s)"));
    if (!vals.empty() || !tspec->retsknown) {
        // For long-distance returns, references, including those a returned
        // value holds, must not be rooted in frames that unwind. One out of a
        // function value's body is mapped through the calls it leaves; one
        // written in a named function must conservatively be rooted at
        // globals/static.
        if (tf != (int)frames.size() - 1) {
            for (auto &v : vals) {
                if (frames.back().isfunval) {
                    ReturnThroughCalls(v, tf, r);
                    continue;
                }
                auto isrs = IsRefOrSlice(v.type);
                if (!isrs && !HoldsPlainRef(v.type)) continue;
                const Roots &roots = isrs ? v.AsRoots() : ContentsOf(v);
                if (roots.Any([](const RootAlt &a) { return a.root && !a.root->isglobal; }))
                    Error(r, "a long-distance return may only carry references to "
                             "globals or static data");
            }
        }
        for (size_t i = 0; i < vals.size(); i++)
            DeferShrinksAtExit(r, vals[i], expectone(i) ? expectone(i) : vals[i].type,
                               frames[tf].scopebase, "return");
        RecordReturn(tspec, vals, r);
    }
    // The return leaves every scope of its function, and of the calls
    // between here and it: nothing they declared may still hold a linear
    // value, but for a trusted fn's linear parameters at its own return.
    auto local = tf == (int)frames.size() - 1;
    RequireLinearConsumed(frames[tf].varbase, r,
                          local ? string("this return")
                                : cat("this return, which leaves ", frames[tf].sf->name,
                                      " and the calls between"),
                          local && frames[tf].sf->trusted ? tspec : nullptr);
    RunLinearClaims(frames[tf].scopebase);
    NoteExit(tf);
    reachable = false;
}

// ------------------------------------------------------------------
// Thread entry points (§11.2): one specialization per thread_fn, made by
// a spawn or by the driver rather than by a call. A spawn needs only its
// signature; the body is checked later, as a root (CheckSpawned).

inline FnSpec *TypeCheck::EnsureThreadSpec(SFunction *sf, Line l) {
    if (sf->brokensig) throw Abandoned {};
    // One an earlier spawn made, the checks below passed: a call makes none
    // (GetOrCreateSpec).
    if (auto &made = SpecsOf(sf); !made.empty()) {
        // Its one check failed (FnSpec::failed): what that reported stands
        // for this spawn too.
        if (made[0]->failed) throw Abandoned {};
        return made[0];
    }
    if (!sf->generics.empty()) Error(l, cat("thread_fn ", sf->name, " cannot be generic"));
    if (sf->has_rets) Error(l, cat("thread_fn ", sf->name, " cannot return values"));
    auto spec = ast.NewFnSpec();
    spec->sf = sf;
    for (auto &p : sf->params) {
        if (!p.type)
            Error(l, cat("thread_fn ", sf->name, " needs fully typed parameters"));
        auto t = Subst(p.type);
        ValidateType(t, sf->line, VT_PARAM);
        if (!IsFlat(t))
            Error(l, cat("thread_fn parameters must be flat (§11.2), not ", TypeStr(t)));
        spec->argtypes.push_back(t);
    }
    spec->roots.resize(spec->argtypes.size());
    RootArg noview;
    noview.cls = -1;
    spec->views.resize(spec->argtypes.size(), noview);
    SpecsOf(sf).push_back(spec);
    // One a frame's layout check makes is not the program's (SpecsOf).
    if (!layoutdepth) spawned.push_back({ spec, l });
    return spec;
}

// ------------------------------------------------------------------
// Calling a function value F(a): the body is cloned and checked inline
// in the lexical environment it was written in (§7.6).

inline Val TypeCheck::CheckFunValCall(Call *c, const FnValBind &fb, TypeExpr *expected) {
    if (c->trailing)
        Error(c, "a function value call cannot itself take a trailing block");
    if (fb.named) {
        vector<SFunction *> cands = fb.set ? *fb.set : vector<SFunction *> { fb.named };
        Node *nopre = nullptr;
        return ResolveCall(c, cands, fb.env, fb.named->name, nullptr, nopre, MarkFlow(),
                           nullptr, expected);
    }
    auto fv = fb.fv;
    // The body runs in this body's state, as part of the calling statement:
    // kills hold neither into it nor out of it (Kill), as across any call.
    cur.kills.clear();
    if (!c->tyargs.empty()) Error(c, "a block takes no type arguments");
    vector<Val> argvals;
    argvals.reserve(c->args.size());
    // Checked again against the parameters below, from here, as a call's
    // are (ResolveCall).
    auto entry = MarkFlow();
    for (auto a : c->args) {
        PathScope ps(*this, a);
        auto v = CheckV(a, nullptr);
        a->exprtype = v.type;
        argvals.push_back(std::move(v));
    }
    vector<Param> params;
    if (fv->explicit_params) {
        params = fv->params;
        if (params.size() != argvals.size())
            Error(c, cat("this function value takes ", (int64_t)params.size(),
                         " argument(s), ", (int64_t)argvals.size(), " given"));
    } else if (argvals.size() == 1) {
        Param p;
        p.name = "it";
        params.push_back(p);
    } else if (!argvals.empty()) {
        Error(c, "a block with multiple arguments needs named parameters (x, y => ...)");
    }
    // A non-fixed lvalue binds an untyped parameter by reference (§4.1).
    for (size_t i = 0; i < params.size(); i++) {
        if (params[i].type) continue;
        RefArg(c->args[i], argvals[i]);
        c->args[i]->exprtype = argvals[i].type;
    }
    // Parameter types: annotations resolve in the defining environment.
    vector<TypeExpr *> ptypes;
    for (size_t i = 0; i < params.size(); i++) {
        if (params[i].type) {
            auto t = SubstEnv(params[i].type, fb.env);
            ValidateType(t, c->line, VT_PARAM);
            ptypes.push_back(t);
        } else {
            auto nt = NaturalType(argvals[i]);
            if (!nt || nt->kind == TY_VOID || nt == fntype)
                Error(c->args[i], "cannot infer a type for this argument");
            // An untyped parameter borrows a linear value, as a function's
            // does.
            if (nt->lq) nt = ast.BorrowedOf(nt);
            ptypes.push_back(nt);
        }
        if (!params[i].type || params[i].type->kind != TY_SLICE) NoArrayJoin(argvals[i]);
    }
    LoadSliceArgs(argvals, ptypes);
    RefSliceArgs(argvals, ptypes, c->line);
    RewindFlow(entry);
    {
        DestScope ds(*this, Dest {});
        for (size_t i = 0; i < ptypes.size(); i++) {
            auto byref = argvals[i].storagebranches && ptypes[i]->kind == TY_REF;
            if (!byref) RefCopyWarnings(argvals[i]);
            auto viewed = ViewedWhole(c->args[i], argvals[i], ptypes[i]);
            auto fi = (int)frames.size() - 1;
            auto calls = frames[fi].cyclecalls;
            auto v = CheckArg(c->args[i], ptypes[i]);
            CheckCycleInit(ptypes[i], cat("parameter ", params[i].name, " of a block"), fi, calls);
            // A control construct whose branches this bound by reference, or
            // viewed whole, is that reference or slice, rooted where its
            // branches are, and a [] a view of its temporary.
            if (byref || viewed) argvals[i] = v;
        }
    }
    // Check the body inline, with lookups chaining to the definer. The body
    // checked here is an environment of its own (FnSpec::isfunval), so what
    // it declares and specializes captures this clone's variables.
    auto named = NamedSpec(fb.env);
    auto env = ast.NewFunValEnv();
    env->sf = named ? named->sf : nullptr;
    env->lexparent = fb.env;
    // A block runs inside the function calling it, as text of the function
    // it was written in.
    auto writer = named ? named->sf : CurRealFrame().sf;
    Frame f;
    f.sf = writer;
    f.spec = CurRealFrame().spec;
    if (f.spec) f.spec->blocks.insert(fv);
    f.lexspec = env;
    f.lexframe = fb.env ? LexFrame(fb.env) : 0;
    f.scopebase = (int)scopes.size();
    f.varbase = (int)vars.size();
    f.callline = c->line;
    f.expansiontrace = c->expansiontrace;
    f.isfunval = true;
    f.bodyidx = (int)outerbodies.size();
    frames.push_back(f);
    PushScope(SK_FN);
    c->fvparams.clear();
    for (size_t i = 0; i < params.size(); i++) {
        auto vd = NewVar(params[i].name, ptypes[i], c->line, params[i].isvar);
        vd->assigned = vd->maybeassigned = true;
        TrackLinear(vd);
        // A borrow of what a linear variable holds or points at: a take()
        // through it is one through that variable (LinearPath).
        if (linearused && !params[i].isvar && IsPlainRef(ptypes[i]) && !ptypes[i]->lq) {
            auto an = c->args[i];
            while (auto u = Is<Unary>(an)) an = u->child;
            if (auto id = Is<Ident>(an); id && id->vdef) {
                auto src = id->vdef;
                auto ht = src->narrowed ? src->narrowed : src->type;
                if (src->linearalias) vd->linearalias = src->linearalias;
                else if (src->linear && ht &&
                         (IsPlainRef(ht) ? ht->lq : LinearPointee(ht) != nullptr))
                    vd->linearalias = src;
            }
        }
        if (IsRefOrSlice(ptypes[i])) {
            BindRefProvenance(vd, argvals[i]);
            if (ptypes[i]->cq) vd->ref.writable = false;
        } else if (HoldsPlainRef(ptypes[i])) {
            NoteHolderBinding(vd, argvals[i], c->args[i]);
        }
        // A literal parameter handed to the block stays one inside it.
        if (argvals[i].unsized && !params[i].type && !params[i].isvar) {
            vd->unsized = true;
            vd->unsizedorigin = argvals[i].unsizedparam;
        }
        c->fvparams.push_back(vd);
    }
    c->fvbody = (Block *)fv->body->Clone(ast);
    BlockScope bs(*this, c->fvbody);
    CheckStmts(c->fvbody);
    Val v = VoidVal();
    auto resultdest = callresultdsts.empty() ? Dest {} : callresultdsts[0];
    bool needslocation = false;
    if (auto tail = c->fvbody->tail) {
        if (IsValuelessTail(tail)) {
            CheckStmtExpr(tail);
        } else {
            frames.back().tailvalue = true;
            auto dest = resultdest;
            dest.used = &needslocation;
            DestScope rd(*this, dest);
            v = CheckValue(c->fvbody->tail, nullptr);
            NoRelRefCopy(c->fvbody->tail, v.type);
            // The block's value is the call's: a linear one moves into it.
            if (v.type && !v.isnull && !v.emptyarr && (linearused || v.type->lq) &&
                HoldsLinear(v.type))
                ConsumeLinear(c->fvbody->tail, v.pointee);
        }
    }
    // Storage provenance is supplied independently of a destination type:
    // the block still infers its own value type, so [] has no element type.
    if (IsUntypedEmptyArray(v.type))
        Error(c->fvbody->tail, "cannot infer the element type of []: a block's value is checked "
                               "without its call's destination type (§7.6); end the block with an "
                               "annotated local instead, as in `let e: T[] = []; e`");
    c->fvbody->exprtype = v.type;
    if (needslocation && !ResultLayoutFits(v.type, expected))
        Error(c, "a block result containing relative links to its destination cannot change "
                 "representation; construct the receiver's type in the block");
    if (needslocation && resultdest.fill)
        Error(c, "a block result containing relative links to its destination cannot be a "
                 "resize fill value, which is constructed once and copied");
    if (needslocation && resultdest.used) *resultdest.used = true;
    PopScope();
    frames.pop_back();
    cur.kills.clear();
    // The block's parameters and locals end with it, before whatever
    // receives its value, as a bare block's do.
    CheckBranchRoot(v, CurDepth(), c->fvbody->tail, "block");
    // The result has the calling statement's lifetime (§9.2), with no
    // storage to bind by reference even where the tail names a variable.
    // Fresh construction still uses the receiver (BuiltWhereReceived).
    return TempCopy(v);
}

// A result with links into its receiving root cannot pass through a layout
// adapter that stages or moves its bytes. A variant can construct directly
// behind its ADT's tag, in either mode.
inline bool TypeCheck::ResultLayoutFits(TypeExpr *from, TypeExpr *to) {
    if (!to || to->kind == TY_VOID || TopConstEq(from, to)) return true;
    return from->kind == TY_VARIANT && to->kind == TY_ENUM && SameAdt(AdtOf(from), to);
}

// Relate a relative link's target to its receiving root. A named result's
// root is a caller-supplied location, independent of argument slots. A
// relationship between parameter classes and captured storage is likewise
// checked at every call, rather than assumed from the call that first
// specialized the body. Concrete local roots must agree here.
inline bool TypeCheck::RelativeDestination(const Roots &source, Dest dest, Node *at, bool record,
                                          bool forwarding) {
    if (source.None() || dest.unknown) return true;
    if (!source.Exact() || (!dest.result && !dest.roots.Exact())) return false;
    auto roots = source;
    auto spec = CurRealFrame().spec;
    if (dest.result && dest.result != spec) {
        auto target = FrameOfSpec(dest.result);
        if (target < 0) return false;
        for (auto k = RealFrameIndex(); k > target; k--) {
            auto s = frames[k].spec;
            if (frames[k].isfunval || !s || s == dest.result) continue;
            if (record) s->storesout = true;
            for (auto &a : roots.alts)
                if (IsTemp(a.root) || (a.root && a.root->ownerspec == s)) return false;
            if (!frames[k].argvals) continue;
            Roots mapped;
            for (auto &a : roots.alts)
                mapped.Add(RetAltVal(s, a, *frames[k].argvals, ast.voidtype, at).AsRoots());
            roots = mapped;
        }
        spec = dest.result;
        if (!roots.Exact()) return false;
    }
    auto have = roots.Root(), want = dest.roots.Root();
    auto same = !dest.result && have && want &&
                (have == want || (PoolOf(have) && PoolOf(have) == PoolOf(want)));
    // One parameter class names one particular root within the activation,
    // even when the caller can only bound where that argument points.
    if (same) {
        if (record && dest.used) *dest.used = true;
        return true;
    }
    if (!dest.result && !dest.used && !forwarding) return false;
    auto local = [&](VarDef *r) {
        return IsTemp(r) || (r && r->ownerspec == spec && !r->isglobal);
    };
    if (!spec || !have || local(have) || (!dest.result && local(want))) return false;
    if (!dest.result && !IsClassRoot(have) && !IsClassRoot(want)) return false;
    if (!record) return true;
    if (dest.used) *dest.used = true;
    FnRecord::RelativeStore rs;
    rs.source.Set(have, true);
    if (dest.result) rs.result = dest.resultindex;
    else rs.destination.Set(want, true);
    auto &stores = spec->record.relativestores;
    if (none_of(stores.begin(), stores.end(), [&](const auto &s) {
            return s.result == rs.result && s.source == rs.source && s.destination == rs.destination;
        }))
        stores.push_back(rs);
    return true;
}

inline void TypeCheck::CheckCalleeRelative(Call *call, FnSpec *spec, vector<Val> &args) {
    if (!reachable) return;
    // A named variable array is built in place with its length prefix in
    // front of it (§7.3). A receiver of another representation takes its
    // elements without that prefix, moved together, which keeps their links
    // to one another, but not one to the array as a whole (§3.9).
    auto rt = spec->rets.empty() ? nullptr : spec->rets[0];
    if (rt && rt->kind == TY_ARRAY && rt->arr->akind == A_VAR &&
        !ResultLayoutFits(rt, callresulttype) && NamedResultOf(spec)) {
        vector<TypeExpr *> pointees;
        SelfRelPointees(rt->arr->sub, pointees);
        for (auto p : pointees)
            if (TypeEq(p, rt) || CanContain(p, rt))
                Error(call, cat("the result of ", spec->sf->name, ", a named ", TypeStr(rt),
                                ", is received as ", TypeStr(callresulttype), ", which keeps "
                                "its elements without the ", TypeStr(rt), " around them; a "
                                "self-relative reference in them may point at that ",
                                TypeStr(rt), " as a whole (§3.9): receive it as ",
                                TypeStr(rt), ", or return the receiver's type"));
    }
    auto rec = RecordOf(spec);
    if (!rec) return;
    // A recursive call may append to this very record through its caller.
    auto stores = rec->relativestores;
    auto mapped = [&](const Roots &roots) {
        Roots out;
        for (auto &a : roots.alts)
            out.Add(RetAltVal(spec, a, args, ast.voidtype, call).AsRoots());
        return out;
    };
    for (auto &s : stores) {
        auto source = mapped(s.source);
        Dest dest;
        if (s.result < 0) dest = Dest(mapped(s.destination));
        else {
            auto i = (size_t)s.result;
            if (i < callresultdsts.size()) dest = callresultdsts[i];
            else if (callforwarding && !callresultdsts.empty() && callresultdsts[0].result) {
                dest = callresultdsts[0];
                dest.resultindex += s.result;
            }
            if (dest.fill)
                Error(call, "a result containing relative links to its destination cannot be a "
                            "resize fill value, which is constructed once and copied");
            auto want = i == 0 ? callresulttype : nullptr;
            if (!want && dest.result && (size_t)dest.resultindex < dest.result->rets.size())
                want = dest.result->rets[dest.resultindex];
            if (i < spec->rets.size() && !ResultLayoutFits(spec->rets[i], want))
                Error(call, "a result containing relative links to its destination cannot change "
                            "representation; return the receiver's type");
        }
        if (!RelativeDestination(source, dest, call, true, true)) {
            auto target = source.Root() ? string(source.Root()->name) : string("static data");
            auto receiver = dest.result ? cat("result ", dest.resultindex + 1, " of ", dest.result->sf->name)
                : dest.roots.Root() ? string(dest.roots.Root()->name) : string("a temporary or argument slot");
            Error(call, cat("a relative reference must point within the same root as its location "
                            "(§3.9); call of ", spec->sf->name, " links a target rooted at ",
                            target, " to receiving storage ", receiver));
        }
    }
}

inline TypeExpr *TypeCheck::SubstEnv(TypeExpr *t, FnSpec *env) {
    Frame f;
    f.lexspec = env;
    f.lexframe = -1;
    f.scopebase = (int)scopes.size();
    f.varbase = (int)vars.size();
    frames.push_back(f);
    auto r = Subst(t);
    frames.pop_back();
    return r;
}

}  // namespace goose
