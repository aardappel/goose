// Goose compiler — codegen's function bodies (definitions of CodeGen
// members, codegen.h): named results (§7.3), the two top-caching modes,
// element-run twins (C.3), and the emission of every specialization, the
// globals (§11.1) and main.
#pragma once

namespace goose {

// ------------------------------------------------------------------
// Function bodies.

// §7.3 for a body the optimizer spliced in: an inlined call in a
// construction context still has a destination, so bind the block's named
// result to it rather than to a stack of its own -- its elements are then
// written where the value has to end up, and the `return` only completes
// the receiving metadata. Applies where the local's raw elements are
// exactly the ones the destination wants; returns the bound local, or null.
inline const VarDef *CodeGen::OpenIbNrvo(InlineBlock *ib, const Dst &d) {
    if (d.k != DK_STACK || !ib->spec || ib->spec->rets.size() != 1) return nullptr;
    auto vd = NamedResult(ib->body, ib->sf, 1, 0);
    if (!vd || !IsBytesT(vd->type) || nrvo.count(vd)) return nullptr;
    auto ct = vd->type;
    NrvoDest nd;
    nd.stk = d.s;
    nd.inlined = true;
    if (!IsResz(ct)) {
        // A packed value of the same layout needs no separate metadata:
        // its declaration and every return can share the destination.
        if (!d.lenlv.empty() || !d.t || !TEq(ct, d.t)) return nullptr;
        nrvo[vd] = nd;
        return vd;
    }
    if (!d.lenlv.empty()) {
        // An element-run or resizable receiver: raw elements plus a count.
        if (!d.t) return nullptr;
        auto elems = ct->kind == TY_ARRAY && d.t->kind == TY_ARRAY &&
                     (IsResz(d.t) || d.t->arr->akind == A_VAR) &&
                     TEq(ct->arr->sub, d.t->arr->sub);
        if (!TEq(ct, d.t) && !elems) return nullptr;
        nd.lenlv = d.lenlv;
        nd.fo = IsFrameObj(ct);
    } else {
        // A value receiver: the elements need a length prefix in front of
        // them. Its storage is the slot's where the receiver names one (the
        // retarget GenConstruct does at the leaf), else the one the call
        // itself would have written, the result type's.
        auto at = ib->spec->rets[0];
        if (!at || at->kind != TY_ARRAY) return nullptr;
        if (d.t) {
            if (d.t->kind != TY_ARRAY || !TEq(d.t->arr->sub, at->arr->sub)) return nullptr;
            at = d.t;
        }
        if (at->arr->akind != A_VAR) return nullptr;
        if (ct->kind != TY_ARRAY || !TEq(ct->arr->sub, at->arr->sub)) return nullptr;
        nd.prefix = true;
        nd.at = at->arr;
    }
    // The inlined body may push through a reference to its named result.
    // Both that reference and the enclosing literal need the same top.
    ShareConsTop(d.s);
    nrvo[vd] = nd;
    return vd;
}

// What `d`, bound to `init`, stands for (refalias): the resizable or root variable
// `&v` names, or the reference variable an identifier names, followed
// through that one's own alias. Null where d has to be a C variable: it can
// be rebound, a nested function captures it (and is handed its address),
// it is pool-shaped, or the initializer is anything but such a name. A
// parameter, an alias, and a captured reference that cannot be rebound hold
// the same value as long as d is live; a resizable variable's header and
// stack never move, nor do a root owner's descriptor slots.
inline const VarDef *CodeGen::AliasTarget(VarDef *d, Node *init, Node *&path) {
    path = nullptr;
    auto cache_ref = [&](TypeExpr *t) {
        return IsFatRef(t) || (t->kind == TY_REF && IsRoot(t->ref->sub));
    };
    if (!d || !init || !curspec || d->isvar || d->isglobal || d->reusable || !d->type ||
        !cache_ref(d->type) || d->type->ref->optional || PrefVar(d) || d->captured ||
        capturedvars.count(d))
        return nullptr;
    // A reference variable that stands for its whole life for what it holds:
    // a parameter, an alias, a captured reference, none of them rebindable.
    auto fixedref = [&](const VarDef *t) -> const VarDef * {
        if (!t || !t->type || !cache_ref(t->type)) return nullptr;
        if (refalias.count(t)) return t;
        if (t->isvar || t->isglobal || t->reusable || PrefVar(t)) return nullptr;
        for (auto p : curspec->params) if (p == t) return t;
        for (auto fv : curinfo->freevars) if (fv == t) return t;
        return nullptr;
    };
    if (auto u = Is<Unary>(init); u && u->op == T_BITAND) {
        if (!u->child->exprtype || !TEq(d->type->ref->sub, u->child->exprtype)) return nullptr;
        if (auto id = Is<Ident>(u->child)) {
            auto t = id->vdef;
            if (!t || !t->type || t->reusable || (!IsResz(t->type) && !IsRoot(t->type)))
                return nullptr;
            return t;
        }
        // A frame object's tail, by fields from a variable that holds the
        // object or from a reference that stands for one: a C member of a
        // header that never moves, on the object's own stack. A reference
        // field on the way can be rebound, and leads elsewhere anyway.
        auto n = u->child;
        Dot *component = nullptr;
        while (auto dot = Is<Dot>(n)) {
            if (!dot->IsField() || !dot->obj->exprtype) return nullptr;
            component = dot;
            n = dot->obj;
            if (!Is<Ident>(n) && n->exprtype->kind == TY_REF) return nullptr;
        }
        auto id = Is<Ident>(n);
        if (n == u->child || !id || !id->vdef || !id->vdef->type) return nullptr;
        auto t = id->vdef;
        if (component && IsRoot(t->type)) t = t->components[component->fieldidx];
        if (IsResz(t->type) ? t->reusable : !fixedref(t)) return nullptr;
        path = u->child;
        return t;
    }
    auto id = Is<Ident>(init);
    auto t = id ? id->vdef : nullptr;
    if (!t || !t->type || !init->exprtype || !TEq(init->exprtype, d->type)) return nullptr;
    // A receiver the checker takes the reference of in place.
    if ((IsResz(t->type) || IsRoot(t->type)) && !t->reusable && TEq(d->type->ref->sub, t->type))
        return t;
    if (!TEq(t->type, d->type)) return nullptr;
    if (auto it = refalias.find(t); it != refalias.end()) {
        if (auto pit = aliaspath.find(t); pit != aliaspath.end()) path = pit->second;
        return it->second;
    }
    return fixedref(t);
}

// `&x` or `&x.f.g` of a variable: a reference that, made here, is only
// handed on -- to a call, which syncs whatever it is handed a stack in, into
// a value, which is passed to calls the same way or read back out of a field
// (where it counts again), or to an alias, which stands for what it names.
inline bool CodeGen::HandedRef(Node *n) {
    auto un = Is<Unary>(n);
    return un && un->op == T_BITAND && Is<Ident>(FieldChainRoot(un->child, false));
}

// The node a run of field accesses `x.f.g` starts from (n itself where n is
// no field access), or null where the run takes a property or a variant
// constant, or goes through a reference not held in a variable: a reference
// field can be rebound, and leads to another stack anyway. With `typed`, an
// object without a type gives null too.
inline Node *CodeGen::FieldChainRoot(Node *n, bool typed) {
    while (auto d = Is<Dot>(n)) {
        if (!d->IsField() || (typed && !d->obj->exprtype)) return nullptr;
        n = d->obj;
        if (!Is<Ident>(n) && n->exprtype && n->exprtype->kind == TY_REF) return nullptr;
    }
    return n;
}

// Every binding of the body that AliasTarget accepts, in source order, so
// that an alias of an alias resolves to the first one's target.
inline void CodeGen::FindRefAliases(FnSpec *sp) {
    for (auto p : sp->params)
        if (auto it = knownrootparams.find(p); it != knownrootparams.end()) refalias[p] = it->second;
    auto bind = [&](VarDef *d, Node *init) {
        Node *path = nullptr;
        auto t = AliasTarget(d, init, path);
        if (!t) return;
        refalias[d] = t;
        if (path) aliaspath[d] = path;
    };
    function<void(Node *)> walk = [&](Node *n) {
        if (!n) return;
        if (auto vd = Is<VarDecl>(n); vd && vd->defs.size() == vd->inits.size()) {
            for (size_t i = 0; i < vd->defs.size(); i++) bind(vd->defs[i], vd->inits[i]);
        }
        if (auto c = Is<Call>(n); c && c->fvbody) {
            for (size_t i = 0; i < c->fvparams.size() && i < c->args.size(); i++)
                bind(c->fvparams[i], c->args[i]);
        }
        RunChildren(n, walk);
    };
    walk(sp->body);
}

// Which classes of stacks this specialization caches the tops of (see the
// note above toporder in codegen.h). A reference to a resizable carries its
// stack inside the reference value, so it is a second spelling of a stack the
// body may also name directly; each class is cached only where nothing the
// body holds can be such a second spelling of one of its stacks:
//  * its own indexed stacks, which only a fat reference rooted at one of its
//    own locals could also name: none may be held anywhere but in a
//    parameter, a free variable or an alias. A fat reference read out of a
//    field or an element, returned by a call, or held in a variable of any
//    other kind can be dereferenced right here, and might be one. Taking one
//    of a variable does not count: that value is only handed on;
//  * the globals' dedicated stacks, which a parameter or a captured
//    reference may also be rooted at: any such parameter must be a proven
//    alias of its global owner, and there must be no captured reference;
//  * its captured resizables' stacks (`<fv>_stk`), likewise: a parameter or
//    a captured reference might be rooted at the same variable; and one
//    that is its function's named result lives at that function's
//    destination, where a `return ... from` to it builds its value, so
//    there must be no such return here either;
//  * its return destinations (`gs_dst<i>`), which a caller may hand over as
//    a global's stack, a parameter's, or one a captured variable is on:
//    none of those may be named, and nothing returns to a gs_fdst_ channel;
//  * its reference parameters' stacks, where RefTopsOk clears it.
// Own stacks never meet another class: a caller's expressions cannot name
// them. Of the rest, no two classes that could share a stack are cached
// together.
inline void CodeGen::PlanTopClasses(FnSpec *sp) {
    topown = topglob = topcap = topdst = reftops = false;
    auto &fvs = sinfo[sp].freevars;
    auto isparam = [&](const VarDef *v) {
        return std::find(sp->params.begin(), sp->params.end(), v) != sp->params.end();
    };
    auto isfv = [&](const VarDef *v) { return std::find(fvs.begin(), fvs.end(), v) != fvs.end(); };
    // A pool reference carries its stack (and its freelist's) as well.
    auto carries = [&](const VarDef *v) {
        return v && (PrefVar(v) || (v->type && v->type->kind == TY_REF &&
                                   (IsResz(v->type->ref->sub) || IsRoot(v->type->ref->sub))));
    };
    auto fatparam = false, fatfv = false, capresz = false, globals = false, unknown = false;
    for (size_t i = 0; i < sp->params.size(); i++) {
        if (knownrootparams.count(sp->params[i])) globals = true;
        else if (carries(sp->params[i]) || IsPoolParam(sp, i)) fatparam = true;
    }
    for (auto fv : fvs) {
        if (fv->reusable || carries(fv)) fatfv = true;
        else if (fv->type && (IsResz(fv->type) || IsRoot(fv->type))) capresz = true;
    }
    // A return exiting this function or an inlined body stays here; any
    // other target constructs into a gs_fdst_ channel (§7.9).
    set<SFunction *> localexits { sp->sf };
    auto farreturn = false;
    function<void(Node *)> ibs = [&](Node *n) {
        if (!n) return;
        if (auto ib = Is<InlineBlock>(n)) localexits.insert(ib->sf);
        RunChildren(n, ibs);
    };
    ibs(sp->body);
    function<void(Node *)> walk = [&](Node *n) {
        if (!n) return;
        if (n->exprtype && (IsFatRef(n->exprtype) ||
            (n->exprtype->kind == TY_REF && IsRoot(n->exprtype->ref->sub)))) {
            if (!Is<Ident>(n) && !HandedRef(n)) unknown = true;
        }
        // A projected reference is used here, without a call boundary to
        // synchronize its owner's cached components (including inlined &x).
        if (auto d = Is<Dot>(n); d && d->obj->exprtype &&
            d->obj->exprtype->kind == TY_REF && IsRoot(d->obj->exprtype->ref->sub) &&
            !Is<Ident>(d->obj)) unknown = true;
        if (auto r = Is<Return>(n); r && !localexits.count(r->target)) farreturn = true;
        NodeVars(n, [&](const VarDef *v) {
            if (!v) return;
            if (carries(v) && !refalias.count(v) && !isparam(v) && !isfv(v)) unknown = true;
            if (v->isglobal && v->type && (IsBytesT(v->type) || HoldsFatRef(v->type)))
                globals = true;
        });
        RunChildren(n, walk);
    };
    walk(sp->body);
    auto nonfixedret = false;
    for (auto rt : sp->rets) nonfixedret |= IsBytesT(rt);
    topown = !unknown;
    topglob = topown && !fatparam && !fatfv;
    topcap = topglob && capresz && !farreturn;
    topdst = topglob && !capresz && !globals && nonfixedret && !farreturn && !fromids.count(sp);
    reftops = !topglob && RefTopsOk(sp, farreturn);
    cachetops = topown || reftops;
}

// Whether this specialization may cache the tops of the stacks it reaches
// through its reference parameters (the reftops mode; see the note above
// toporder). Every condition below rules out a second spelling of one of
// those stacks, or a way for one to move without a mark:
//  * each fat reference in the body is a parameter, named directly, so
//    `<p>.stk` is its one spelling and is in scope throughout. A reference
//    from a field, an element or an `&` here has no parameter to name;
//  * the fat parameters' root classes are distinct and every one of them
//    was rooted exactly at its call sites, which is what §10.2 proves
//    distinct: two exact roots that differ are two variables. An inexact
//    root only bounds a lifetime (§9.5), so two of them may still be one
//    stack, and two parameters in one class are not proven equal either;
//    both cases would need one cache for two stacks. With more than one fat
//    parameter every root must also be concrete (RootArg::concrete): a class
//    standing for a caller's own parameter may otherwise name a global, or a
//    variable that caller passes as another argument;
//  * nothing else the body names can be one of those stacks: no global of
//    a parameter's pointee type (a reference parameter may well be rooted
//    at one, and the specialization key does not record which), no captured
//    or by-value resizable, no return destination, and no long-distance
//    return channel: neither this function's own nor the one a return here
//    to a function further out constructs into (`farreturn`), a stack this
//    body cannot place (§7.9).
inline bool CodeGen::RefTopsOk(FnSpec *sp, bool farreturn) {
    auto rootref = [&](TypeExpr *t) { return t->kind == TY_REF && IsRoot(t->ref->sub); };
    auto hasroots = false, hasfat = false;
    for (auto pt : sp->argtypes) {
        hasroots |= rootref(pt);
        hasfat |= IsFatRef(pt);
    }
    // A separately passed component can alias its owner parameter. Keep the
    // shared top in that case; no runtime non-aliasing promise is introduced.
    if (hasroots && hasfat) return false;
    for (auto fv : sinfo[sp].freevars)
        if (fv->type && (IsRoot(fv->type) ||
            (fv->type->kind == TY_REF && IsRoot(fv->type->ref->sub)))) return false;
    set<const VarDef *> fatparams, classes;
    vector<TypeExpr *> pointees;
    auto concrete = true;
    for (size_t i = 0; i < sp->params.size(); i++) {
        auto vd = sp->params[i];
        auto pt = sp->argtypes[i];
        if (!IsFatRef(pt) && !rootref(pt)) continue;
        if (rootref(pt) && vd->isvar) return false;
        if (!vd->refrootknown || !vd->ref.Root() || !vd->ref.Exact() ||
            !classes.insert(vd->ref.Root()).second)
            return false;
        fatparams.insert(vd);
        if (rootref(pt)) {
            for (auto ft : SI(pt->ref->sub)->ftypes)
                if (ft && IsResz(ft)) pointees.push_back(ft);
        } else pointees.push_back(pt->ref->sub);
        concrete &= i < sp->roots.size() && sp->roots[i].concrete;
    }
    if (fatparams.empty() || (fatparams.size() > 1 && !concrete)) return false;
    for (auto pt : sp->argtypes) if (IsResz(pt)) return false;
    for (auto rt : sp->rets) if (IsBytesT(rt)) return false;
    if (fromids.count(sp) || farreturn) return false;
    for (auto fv : sinfo[sp].freevars)
        if (fv->reusable || (fv->type && (IsResz(fv->type) || IsFatRef(fv->type))))
            return false;
    auto ok = true;
    // A frame object's tail has its own addressable header (C.2), but
    // shares the owner's data stack. A parameter may therefore name the
    // whole global, any nested frame-object tail, or the final array.
    auto maybeparam = [&](TypeExpr *gt) {
        for (;;) {
            for (auto pt : pointees) if (TEq(pt, gt)) return true;
            if (!IsFrameObj(gt)) return false;
            auto si = SI(gt);
            gt = si->ftypes[LastRealField(si->st->fields)];
        }
    };
    // An alias stands for a parameter or for a resizable variable, whose
    // spelling it shares; the variable's own identifier is checked where its
    // binding names it.
    auto check = [&](const VarDef *v) {
        if (!v || !v->type) return;
        if ((IsFatRef(v->type) || rootref(v->type)) &&
            !fatparams.count(v) && !refalias.count(v)) ok = false;
        if (v->isglobal && IsBytesT(v->type) && maybeparam(v->type)) ok = false;
        if (v->isglobal && IsRoot(v->type))
            for (auto c : v->components)
                if (c && IsBytesT(c->type) && maybeparam(c->type)) ok = false;
    };
    function<void(Node *)> walk = [&](Node *n) {
        if (!n || !ok) return;
        if (auto d = Is<Dot>(n); d && d->obj->exprtype &&
            rootref(d->obj->exprtype) && !Is<Ident>(d->obj)) {
            ok = false;
            return;
        }
        if (n->exprtype && (IsFatRef(n->exprtype) || rootref(n->exprtype))) {
            // A reference taken of a variable is only handed on: to a call,
            // which syncs everything it is handed a stack in, or to an alias.
            auto id = Is<Ident>(n);
            if (!HandedRef(n) && (!id || !(fatparams.count(id->vdef) || refalias.count(id->vdef)))) {
                ok = false;
                return;
            }
        }
        NodeVars(n, check);
        // A conversion into an index or bound type checks against its
        // array's global header (IndexTypeCheck), which the body need not
        // name otherwise.
        if (auto c = Is<AsCast>(n); c && c->totype && c->totype->ix) check(c->totype->ix->arr);
        RunChildren(n, walk);
    };
    walk(sp->body);
    return ok;
}

inline void CodeGen::ResetFnState() {
    toporder.clear();
    lenslots.clear();
    growth.clear();
    loopparent.clear();
    loopcons.clear();
    uncachedcons.clear();
    loopstack.clear();
    markers = false;
    refstkexprs.clear();
    capstkexprs.clear();
    cachetops = false;
    reftops = false;
    topown = topglob = topcap = topdst = false;
    vnames.clear();
    scopeends.clear();
    refalias.clear();
    aliaspath.clear();
    aliasbound.clear();
    views.clear();
    fieldviews.clear();
    vstk.clear();
    vpool.clear();
    cursors.clear();
    poolbases.clear();
    fvptr.clear();
    fnused.clear();
    fnnextsuffix.clear();
    nrvo.clear();
    fdstsaves.clear();
    openat.clear();
    dsttop0.clear();
    cscopes.clear();
    body.clear();
    tmpn = 0;
    stknext = 0;
    stkmax = 0;
    ind = 1;
    termjump = false;
    fnsimd = SL_NONE;
}

// The element-run twin of a spec (C.3): same body compiled to emit raw
// elements at the destination plus a count, instead of a [len][elems]
// value. Returns its C name, or "" when the spec cannot have one.
inline string CodeGen::EnsureEr(FnSpec *sp) {
    auto it = ernames.find(sp);
    if (it != ernames.end()) return it->second;
    auto rt = sp->rets.size() == 1 ? sp->rets[0] : nullptr;
    auto ok = rt && rt->kind == TY_ARRAY && rt->arr->akind == A_VAR && sp->body &&
              !fromids.count(sp);
    // A named variable array in the twin needs a separate stack until it
    // is copied into the run (DetectNrvo). A recursive call cannot keep
    // such a stack, and a copy cannot keep self-relative links. The caller
    // takes the value form and slides its prefix out in place.
    if (ok)
        if (auto vd = NamedResult(sp->body, sp->sf, 1, 0);
            vd && vd->type && !IsResz(vd->type) && (sp->incycle || HasSelfRelRef(vd->type)))
            ok = false;
    if (!ok) return ernames[sp] = "";
    auto name = Unique(cat(sinfo[sp].cname, "_er"));
    ernames[sp] = name;
    auto ret = SigRet(sp), params = SigParams(sp, false, true);
    Append(protos, FnLinkage(), FnAttrs(sp), ret, " ", name, "(", params, ");\n");
    erqueue.push_back(sp);
    return name;
}

// The members of C type ct in order, where a brace initializer of the
// generated code gives them all; none for any other type.
inline vector<string> CodeGen::BraceFields(const string &ct) {
    if (ct == "gs_rref") return { "hdr", "stk" };
    if (ct == "gs_rhdr") return { "base", "len" };
    if (slicects.count(ct)) return { "data", "len" };
    return {};
}

// The top-level elements of a brace initializer "{ a, b }", split at the
// commas outside parentheses, brackets, braces and literals.
inline vector<string> CodeGen::SplitBraceInit(const string &init) {
    vector<string> parts;
    auto trim = [](string s) {
        auto b = s.find_first_not_of(' '), e = s.find_last_not_of(' ');
        return b == string::npos ? string() : s.substr(b, e - b + 1);
    };
    if (init.size() < 2 || init.front() != '{' || init.back() != '}') return parts;
    auto body = init.substr(1, init.size() - 2);
    int depth = 0;
    size_t start = 0;
    for (size_t i = 0; i < body.size(); i++) {
        auto c = body[i];
        if (c == '"' || c == '\'') {
            for (i++; i < body.size() && body[i] != c; i++)
                if (body[i] == '\\') i++;
        } else if (c == '(' || c == '[' || c == '{') {
            depth++;
        } else if (c == ')' || c == ']' || c == '}') {
            depth--;
        } else if (c == ',' && !depth) {
            parts.push_back(trim(body.substr(start, i - start)));
            start = i + 1;
        }
    }
    parts.push_back(trim(body.substr(start)));
    for (auto &p : parts)
        if (p.empty()) return {};
    return parts;
}

// Moves every declaration of an aggregate-typed C local (a struct, array,
// slice or header typedef; never a scalar or a pointer) out of a finished
// body into a block of declarations for the function's opening brace,
// leaving an initializer behind as an assignment.
// C compiler bug workaround [msvc-block-local-address] (test/cc_bugs/README.md):
// MSVC 19.44 through 19.51 at any optimization level miscompiles a read
// through a *copy* of a
// struct that holds the address of a block-scoped local -- the local's
// stores are treated as dead -- and a slice of a fixed array declared in
// a loop body, passed to an inlined callee, is exactly that shape. A local
// declared at function scope is handled correctly, and every name is
// unique within its function (Unique2), which is what makes the move safe.
inline string CodeGen::HoistAggregateDecls(string &b) {
    static const unordered_set<string> keep = {
        "int8_t", "int16_t", "int32_t", "int64_t", "uint8_t", "uint16_t", "uint32_t",
        "uint64_t", "float", "double", "int", "char", "size_t", "void", "return", "goto",
        "break", "continue", "else", "do", "case", "default", "static", "const", "extern",
        "volatile", "register", "unsigned", "signed", "long", "short", "struct", "union",
        "enum", "typedef", "if", "for", "while", "switch",
    };
    static const unordered_set<string> scalars = {
        "int8_t", "int16_t", "int32_t", "int64_t", "uint8_t", "uint16_t", "uint32_t",
        "uint64_t", "float", "double", "int", "char", "size_t", "void",
    };
    auto isid = [](char c) { return isalnum((unsigned char)c) || c == '_'; };
    string decls, out;
    out.reserve(b.size());
    size_t pos = 0;
    while (pos < b.size()) {
        auto nl = b.find('\n', pos);
        if (nl == string::npos) nl = b.size();
        string_view line(b.data() + pos, nl - pos);
        pos = nl + 1;
        size_t i = 0;
        while (i < line.size() && line[i] == ' ') i++;
        auto indent = i;
        // So is a loop counter declared in a for: the loop's body would be
        // a block of its own.
        if (linedirs && line.substr(i, 5) == "for (") {
            auto ts = i + 5, j = ts;
            while (j < line.size() && isid(line[j])) j++;
            string type(line.substr(ts, j - ts));
            if (!type.empty() && (!keep.count(type) || scalars.count(type)) && j < line.size() &&
                line[j] == ' ') {
                auto ns = ++j;
                while (j < line.size() && isid(line[j])) j++;
                string name(line.substr(ns, j - ns));
                if (!name.empty() && !isdigit((unsigned char)name[0]) &&
                    line.substr(j, 3) == " = ") {
                    Append(decls, "    ", type, " ", name, ";\n");
                    out.append(line.substr(0, ts));
                    out.append(line.substr(ns));
                    out += '\n';
                    continue;
                }
            }
        }
        auto ts = i;
        while (i < line.size() && isid(line[i])) i++;
        string type(line.substr(ts, i - ts));
        bool hoist = false;
        string name, init;
        // Under -g scalars and pointers move too: a C block that
        // declares a variable is a lexical block in the debug information,
        // and a debugger puts a breakpoint location in each block a line's
        // code passes through, so one Goose line would stop several times.
        string stars;
        auto scalar = linedirs && scalars.count(type);
        if (!type.empty() && !isdigit((unsigned char)type[0]) && (!keep.count(type) || scalar) &&
            i < line.size() && line[i] == ' ') {
            i++;
            if (linedirs)
                while (i < line.size() && line[i] == '*') stars += '*', i++;
            auto ns = i;
            while (i < line.size() && isid(line[i])) i++;
            name = string(line.substr(ns, i - ns));
            if (!name.empty() && !isdigit((unsigned char)name[0])) {
                auto rest = line.substr(i);
                if (rest == ";") hoist = true;
                else if (rest.size() > 4 && rest.substr(0, 3) == " = " && rest.back() == ';') {
                    init = string(rest.substr(3, rest.size() - 4));
                    hoist = true;
                }
            }
        }
        if (!hoist) {
            out.append(line);
            out += '\n';
            continue;
        }
        Append(decls, "    ", type, " ", stars, name, ";\n");
        if (!init.empty()) {
            out.append(indent, ' ');
            if (init[0] != '{') {
                Append(out, name, " = ", init, ";\n");
                continue;
            }
            // A brace initializer of a slice or core reference type gives
            // every member, and becomes their assignments: TinyCC compiles
            // a compound literal into a memset call that zeroes it, its
            // stores, and a copy. The members' values never read the
            // variable, whose declaration they initialized. Any other one
            // becomes a compound literal (C99).
            auto fs = BraceFields(type);
            auto vals = fs.empty() ? vector<string>() : SplitBraceInit(init);
            if (fs.empty() || vals.size() != fs.size()) {
                Append(out, name, " = (", type, ")", init, ";\n");
                continue;
            }
            for (size_t k = 0; k < fs.size(); k++)
                Append(out, k ? " " : "", name, ".", fs[k], " = ", vals[k], ";");
            out += '\n';
        }
    }
    b = out;
    return decls;
}

// A function with versions (§7.12, §11.3): a simd fn, and any function
// whose C holds a `simd for`, which is the function the loop was inlined
// into or the body of the `par for` around it. Its body is written once per
// instruction-set level above the baseline, each under that level's target
// attribute and compiled where the level is above what the program is built
// for and the C compiler gains from it (GS_SIMD_VERSION, runtime.h, of
// whether the function is a simd fn and whether a loop of its was lowered
// to lanes), then the baseline under the function's own name, which starts
// by calling the highest version the CPU supports. Callers, prototypes and
// function values see one function. Every version computes what the
// baseline does: the C is the same text, its integer semantics are spelled
// out, and runtime.h keeps the C compiler from fusing a multiply and an add
// into one rounding in any of them, which the wider instruction sets would
// otherwise let it do.
inline void CodeGen::EmitSimdVersions(bool declared, bool lowered, const string &linkage,
                                      const string &ret, const string &name, const string &params,
                                      const string &fnbody, vector<string> *names) {
    auto test = [&](int lv) {
        return cat("GS_SIMD_VERSION(", lv, ", ", declared ? 1 : 0, ", ", lowered ? 1 : 0, ")");
    };
    // The parameter list is `type name` declarations whose types are
    // typedef names or pointers to them; the names forward the call.
    string args;
    if (params != "void") {
        for (size_t b = 0; b <= params.size();) {
            auto e = std::min(params.find(',', b), params.size());
            auto nb = e;
            while (nb > b && (isalnum((unsigned char)params[nb - 1]) || params[nb - 1] == '_'))
                nb--;
            assert(nb < e);
            Append(args, args.empty() ? "" : ", ", string_view(params).substr(nb, e - nb));
            b = e + 1;
        }
    }
    vector<string> versions(SIMD_LEVELS + 1);
    string any;
    // Every version above the baseline has FMA, so math's mul_add fuses in
    // it whatever the target's mode (runtime.h).
    for (int lv = SIMD_LEVELS; lv >= 1; lv--) {
        versions[lv] = Unique(cat(name, "_simd", lv));
        if (names) names->push_back(versions[lv]);
        Append(any, any.empty() ? "" : " || ", test(lv));
        // A lowered simd for in it (codegen_spmd.h) counts its lanes in the
        // version's registers: 256 bits at level 1, 512 at level 2.
        Append(code, "#if ", test(lv), "\n#undef GS_VBITS\n#define GS_VBITS ",
               lv == 1 ? 256 : 512,
               "\n#undef GS_MUL_ADD_MODE\n#define GS_MUL_ADD_MODE fused\nGS_SIMD_TARGET", lv,
               " static ", ret, " ", versions[lv], "(", params, ") {\n", fnbody,
               "}\n#undef GS_MUL_ADD_MODE\n#define GS_MUL_ADD_MODE GS_MUL_ADD_BASE\n#undef GS_VBITS\n"
               "#define GS_VBITS GS_VBITS_BASE\n#endif\n");
    }
    // A level without a version, the program's own among them, falls out of
    // the switch into the baseline.
    Append(code, linkage, ret, " ", name, "(", params, ") {\n",
           "#if ", any, "\n    switch (gs_simd_level()) {\n");
    for (int lv = SIMD_LEVELS; lv >= 1; lv--) {
        auto call = cat(versions[lv], "(", args, ")");
        Append(code, "#if ", test(lv), "\n");
        if (ret == "void") Append(code, "    case ", lv, ": ", call, "; return;\n");
        else Append(code, "    case ", lv, ": return ", call, ";\n");
        Append(code, "#endif\n");
    }
    Append(code, "    default: break;\n    }\n#endif\n", fnbody, "}\n\n");
}

inline void CodeGen::EmitSpec(FnSpec *sp, bool er) {
    curspec = sp;
    curinfo = &sinfo[sp];
    emiter = er;
    ResetFnState();
    spexpr = curinfo->needssp ? "gs_sp" : "0";
    // A resume function aliases no reference and caches no stack top: a
    // yield would leave either in a C local it does not keep.
    if (!sp->sf->coro) {
        FindRefAliases(sp);
        PlanTopClasses(sp);
    }
    corolabels.clear();
    markers = true;
    // The prologue is the declaration's line, where a breakpoint on the
    // function stops.
    srcline = sp->sf->line;
    if (linedirs) blockends.assign(1, sp->sf->end.line);
    PushSc(SC_FN);
    auto params = SigParams(sp, true, er);
    // The spellings are only known once SigParams has named the parameters.
    if (reftops) {
        for (size_t i = 0; i < sp->params.size(); i++) {
            auto pt = sp->argtypes[i];
            if (pt->kind == TY_REF && IsRoot(pt->ref->sub)) {
                auto owner = VarLoc(sp->params[i]);
                DerefLoc(owner);
                auto si = SI(owner.t);
                for (size_t f = 0; f < si->ftypes.size(); f++)
                    if (si->ftypes[f] && IsResz(si->ftypes[f]))
                        refstkexprs.insert(FieldLocAt(owner, (int)f).stk);
                continue;
            }
            if (!IsFatRef(sp->argtypes[i])) continue;
            auto pn = LocalName(sp->params[i]);
            refstkexprs.insert(cat(pn, ".stk"));
            if (IsPoolParam(sp, i)) refstkexprs.insert(cat(pn, ".flstk"));
        }
    }
    if (topcap)
        for (auto fv : curinfo->freevars)
            if (fv->type && IsResz(fv->type) && !fv->reusable) capstkexprs.insert(vstk[fv]);
    DetectNrvo(sp, er);
    if (fromids.count(sp)) {
        // This is a long-distance return target with nonfixed returns:
        // record our destinations for in-flight values (§7.9).
        EnsureFromChannels(sp);
        auto tid = fromids[sp];
        for (size_t i = 0; i < sp->rets.size(); i++) {
            if (NeedsResultLocation(sp->rets[i])) {
                auto sav = T(), chan = cat("gs_lret_", tid, "_", i);
                L(CT(sp->rets[i]), " *", sav, " = ", chan, ";");
                L(chan, " = gs_r", i, ";");
                fdstsaves.push_back(cat(chan, " = ", sav, ";"));
                continue;
            }
            if (!IsBytesT(sp->rets[i])) continue;
            auto sav = T();
            L("gs_stack *", sav, " = gs_fdst_", tid, "_", i, ";");
            L("gs_fdst_", tid, "_", i, " = gs_dst", i, ";");
            fdstsaves.push_back(cat("gs_fdst_", tid, "_", i, " = ", sav, ";"));
        }
    }
    // A coroutine's parameters are read out of the frame before the switch
    // that continues the body, by every resume.
    auto entered = !sp->sf->coro;
    for (auto st : sp->body->stmts) {
        if (auto vd = Is<VarDecl>(st); !entered && !(vd && vd->coroparam >= 0)) {
            MarkCoroEntry();
            entered = true;
        }
        GenStmt(st);
    }
    if (!entered) MarkCoroEntry();
    if (auto tail = sp->body->tail) {
        auto asvalue = !sp->rets.empty();
        if (auto fi = Is<IfExpr>(tail); fi && !fi->elseb) asvalue = false;
        if (asvalue && !IsVoidT(tail->exprtype)) {
            vector<Node *> vals = { tail };
            auto outer = srcline;   // The tail's own line, as GenAt gives it.
            if (linedirs && tail->line.line > 0) srcline = tail->line;
            GenNormalReturn(vals);
            srcline = outer;
        } else {
            GenStmt(tail);
        }
    }
    if (!termjump) {
        if (curinfo->cret >= 0) {
            L("GS_UNREACHABLE(", DebugLocArgs(sp->sf->line), ");");
            auto d = T();
            L(CT(sp->rets[curinfo->cret]), " ", d, " = {0};");
            L("return ", d, ";");
        } else {
            // Falling off the end returns at the closing `}`.
            if (linedirs && sp->sf->end.line > 0) srcline = sp->sf->end;
            Epilogue("");
        }
    }
    cscopes.clear();
    // Stacks counted from 0 are the outermost callers' (CollectSpecs).
    if (stkmax > 0 && !curinfo->needssp)
        Fail(sp->sf->line, cat("internal: ", curinfo->cname, " uses data stacks without gs_sp"));
    // The element-run twin is the same body: the larger count of the two.
    stackown[sp] = std::max(stackown[sp], stkmax);
    // The regions and the markers resolve now that every stack this body
    // grows, and where it grows it, is known.
    auto plan = PlanTopCaches();
    auto bodyout = ExpandTopMarkers(body, plan);
    assert(bodyout.find("\037gs") == string::npos);
    auto decls = HoistAggregateDecls(bodyout);
    if (sp->sf->coro) {
        auto at = bodyout.find(COROMARK);
        assert(at != string::npos);
        auto from = bodyout.rfind('\n', at);
        from = from == string::npos ? 0 : from + 1;
        auto to = bodyout.find('\n', at);
        bodyout.replace(from, to + 1 - from, CoroEntry(sp));
    }
    string fnbody = paramcopies + decls;
    // A whole-body cache loads at entry; a per-loop one declares and loads
    // itself at its loop's edge.
    for (size_t i = 0; i < toporder.size(); i++)
        if (!plan.fnlocals[i].empty())
            Append(fnbody, "    uint8_t *", plan.fnlocals[i], " = ", toporder[i], "->top;\n");
    fnbody += plan.fnlens;
    // Every global pool's stack is reserved by gs_init_globals, which
    // main runs before anything else, so these are final on entry.
    for (auto &p : poolbases)
        Append(fnbody, "    uint8_t *", p.second, " = ", gnames[p.first], ".base;\n");
    fnbody += bodyout;
    auto name = er ? ernames[sp] : curinfo->cname;
    // Where the function lies in the C, for MergeSpecs, taken once its
    // result type is: nothing emitted for that belongs to the function.
    // Under -g its #line directives lie within it, so a merged-away copy
    // takes its own along.
    auto ret = SigRet(sp);
    if (linedirs) MapFunction(sp, name);
    SpecText st { sp, er, code.size(), 0, { name } };
    LineDir(code, sp->sf->line);
    if (sp->sf->issimd || fnsimd)
        EmitSimdVersions(sp->sf->issimd, fnsimd == SL_LANES, FnLinkage(), ret, name, params, fnbody,
                         &st.names);
    else Append(code, FnLinkage(), FnAttrs(sp), ret, " ", name, "(", params, ") {\n", fnbody,
                "}\n\n");
    if (linedirs) Append(code, LINE_RESET, "\n");
    st.end = code.size();
    spectexts.push_back(std::move(st));
    srcline = Line {};
    curspec = nullptr;
    curinfo = nullptr;
    emiter = false;
    markers = false;
}

// ------------------------------------------------------------------
// Globals (§11.1): C globals plus dedicated data stacks for nonfixed
// ones; initializers run in declaration order before main.

// A C initializer for a compile-time constant of fixed, flat type. Fails
// for everything with a runtime component -- references, slices, ADTs,
// relative references -- leaving the value to gs_init_globals. A global
// that is static data itself stands for its initializer, spelled out
// again, since a C initializer cannot read another object.
inline bool CodeGen::StaticInitX(Node *n, TypeExpr *t, string &out, int64_t budget) {
    if (!n || !t || !IsFix(t) || HasRelRef(t)) return false;
    if (auto id = Is<Ident>(n)) {
        auto it = id->vdef ? gstatic.find(id->vdef) : gstatic.end();
        // An integer constant may be read at a narrower type than its own,
        // which the checker found its value to fit.
        if (it == gstatic.end() ||
            !(TEq(id->vdef->type, t) || (t->kind == TY_INT && id->vdef->type->kind == TY_INT)))
            return false;
        return StaticInitX(it->second, t, out, budget);
    }
    switch (t->kind) {
        case TY_INT: {
            if (auto c = Is<AsCast>(n); c && c->totype && c->totype->ix) {
                auto at = c->totype->ix->arr ? c->totype->ix->arr->type : nullptr;
                if (at && IsArrayKind(at, A_FIXED))
                    return StaticInitX(c->child, ast.NoIndex(c->totype), out, budget);
                return false;
            }
            if (Is<NullLit>(n) && IsIndexOpt(t)) {
                out = IndexNullX(t);
                return true;
            }
            auto i = Is<IntLit>(n);
            if (!i || t->intstorage == IS_VARINT) return false;
            out = i->val < 0 && t->intstorage == IS_U64 ? cat((uint64_t)i->val, "ULL")
                                                        : IntStr(i->val);
            return true;
        }
        case TY_FLT: {
            auto f = Is<FltLit>(n);
            if (!f) return false;
            out = FltStr(f->val, t->fltstorage == FS_F32);
            return true;
        }
        case TY_BOOL: {
            auto b = Is<BoolLit>(n);
            if (!b) return false;
            out = b->val ? "1" : "0";
            return true;
        }
        case TY_STRUCT: {
            auto sl = Is<StructLit>(n);
            auto si = SI(t);
            if (!sl || sl->sinst != si) return false;
            string s = "{ ";
            auto any = false;
            for (size_t fi = 0; fi < si->st->fields.size(); fi++) {
                if (si->st->fields[fi].ispad) continue;   // Pads zero-fill.
                string fx;
                if (!StaticInitX(sl->InitFor((int)fi), si->ftypes[fi], fx, budget)) return false;
                Append(s, any ? ", " : "", ".", Sanitize(si->st->fields[fi].name),
                       " = ", fx);
                any = true;
            }
            out = any ? s + " }" : "{ 0 }";
            return true;
        }
        case TY_ARRAY: {
            auto &a = *t->arr;
            if (a.akind != A_FIXED) return false;
            auto k = ArrSize(t->arr);
            if (k < 1) return false;
            string s = "{ { ";
            if (auto str = Is<StrLit>(n)) {
                if (k > budget || !IsU8(a.sub) || (int64_t)str->val.size() != k) return false;
                for (int64_t e = 0; e < k; e++)
                    Append(s, e ? ", " : "", (int)(uint8_t)str->val[(size_t)e]);
            } else if (auto al = Is<ArrayLit>(n)) {
                string ex;
                if (al->fillval) {
                    if (k > budget || !StaticInitX(al->fillval, a.sub, ex, budget / k)) return false;
                    for (int64_t e = 0; e < k; e++) Append(s, e ? ", " : "", ex);
                } else {
                    if ((int64_t)al->elems.size() != k) return false;
                    for (int64_t e = 0; e < k; e++) {
                        if (!StaticInitX(al->elems[(size_t)e], a.sub, ex, budget)) return false;
                        Append(s, e ? ", " : "", ex);
                    }
                }
            } else {
                return false;
            }
            out = s + " } }";
            return true;
        }
        default: return false;
    }
}

inline void CodeGen::EmitGlobalDecls() {
    for (auto g : ast.globals) {
        for (size_t di = 0; di < g->defs.size(); di++) {
            auto d = g->defs[di];
            auto name = Unique(Sanitize(g->ns, d->name));
            // Registered as they are created; see CacheableStk.
            auto reg = [&](const string &s) { gstkexprs.insert(s); };
            // A member of the instance block (gs_globals_t), and its
            // dedicated stack where it has one.
            auto member = [&](const string &decl) { Append(gblock, "    ", decl, ";\n"); };
            gnames[d] = cat("GS_GL->", name);
            if (IsRoot(d->type)) {
                member(cat(CT(d->type), " ", name));
                for (auto c : d->components) {
                    if (!c) continue;
                    auto cn = Unique(cat("gs_component_", name, "_", c->componentfield));
                    gnames[c] = cat("GS_GL->", cn);
                    auto ct = c->type;
                    member(cat(IsResz(ct) && !IsFrameObj(ct) ? string("gs_rhdr")
                               : IsBytesT(ct) && !IsFrameObj(ct) ? string("uint8_t *")
                               : CT(ct), " ", cn));
                    if (IsBytesT(ct)) {
                        auto stk = Unique(cat("gs_gstk_", cn));
                        member(cat("gs_stack ", stk));
                        gstks[c] = cat("(&GS_GL->", stk, ")");
                        reg(gstks[c]);
                    }
                }
            } else if (IsResz(d->type)) {
                EmitCoreTypes();
                auto stk = Unique(cat("gs_gstk_", name));
                member(cat(RzCT(d->type), " ", name));
                member(cat("gs_stack ", stk));
                gstks[d] = cat("(&GS_GL->", stk, ")");
                reg(gstks[d]);
                if (d->reusable) {
                    auto fln = Unique(cat(name, "_fl"));
                    auto flstk = Unique(cat("gs_gstk_", fln));
                    member(cat("gs_rhdr ", fln));
                    member(cat("gs_stack ", flstk));
                    gpools[d] = { cat("GS_GL->", fln), cat("(&GS_GL->", flstk, ")") };
                    reg(gpools[d].second);
                }
            } else if (IsBytesT(d->type)) {
                auto stk = Unique(cat("gs_gstk_", name));
                member(cat("uint8_t *", name));
                member(cat("gs_stack ", stk));
                gstks[d] = cat("(&GS_GL->", stk, ")");
                reg(gstks[d]);
            } else {
                string init;
                // A `let` global of a const type with a compile-time
                // initializer is never written (§9.5): static data every
                // instance shares, const in C as well, so that the C
                // compiler folds what it reads. Its uses spell it without
                // the qualifier, as the pointers and slices into it that
                // Goose types do not mark const take it. A `var` one may
                // be assigned as a whole.
                if (!d->isvar && d->type->cq && !PrefVar(d) &&
                    StaticInitX(g->inits[di], d->type, init)) {
                    StaticData(data, cat("const ", VarCT(d), " ", name), init);
                    gstatic[d] = g->inits[di];
                    gnames[d] = cat("(*(", VarCT(d), " *)&", name, ")");
                } else if (!d->isvar && d->type->cq && !PrefVar(d) && IsFlatFixed(d->type)) {
                    // Written once, by gs_init_globals before any worker
                    // exists (a long fill, say), then read in place by every
                    // instance: a static all the same, if not a const one.
                    Append(data, DataLinkage(), VarCT(d), " ", name, ";\n");
                    gshared.insert(d);
                    gnames[d] = name;
                } else {
                    member(cat(VarCT(d), " ", name));
                }
            }
        }
    }
}

inline void CodeGen::InitGlobalValue(VarDef *d, Node *init) {
    if (IsRoot(d->type)) {
        auto sl = Is<StructLit>(init);
        assert(sl && sl->sinst->st->isroot);
        for (auto c : d->components) {
            if (!c) continue;
            auto i = c->componentfield;
            InitGlobalValue(c, sl->InitFor(i));
            Ident id(c->line, c->name);
            id.vdef = c;
            id.exprtype = c->type;
            auto ref = c->type->kind == TY_REF ? cat("&", VarLoc(c).s)
                                              : GenRefVal(&id, init->line);
            L(gnames[d], ".", Sanitize(sl->sinst->st->fields[i].name), " = ", ref, ";");
        }
    } else if (IsResz(d->type)) {
        InitGlobalStack(d);
        GenConstruct(init, gstks[d], d->type, GlobalLenLv(d));
    } else if (IsBytesT(d->type)) {
        InitGlobalStack(d);
        GenConstruct(init, gstks[d], d->type);
    } else if (PrefVar(d)) {
        L(gnames[d], " = ", GenPrefVal(init), ";");
    } else if (IsRelRef(d->type)) {
        EmitRelStoreAt(cat("(uint8_t *)&", gnames[d]), d->type, GenX(init),
                       init->line, true, RelValue(init));
    } else {
        GenAny(init, Dst { DK_LVALUE, gnames[d], d->type });
    }
}

inline void CodeGen::EmitGlobalInit() {
    curspec = nullptr;
    curinfo = nullptr;
    ResetFnState();
    spexpr = "0";
    PushSc(SC_FN);
    for (auto g : ast.globals) {
        if (g->inits.empty()) continue;
        PushSc(SC_STMT);
        for (size_t i = 0; i < g->defs.size(); i++) {
            auto d = g->defs[i];
            if (gstatic.count(d)) continue;   // Initialized at its declaration.
            InitGlobalValue(d, g->inits[i]);
        }
        if (termjump) cscopes.back().saves.clear();
        PopSc();
        termjump = false;
    }
    EmitExitRestores(0);
    cscopes.clear();
    stackown[nullptr] = std::max(stackown[nullptr], stkmax);
    auto decls = HoistAggregateDecls(body);
    EmitIndexOptLimits(code);
    Append(code, "static void gs_init_globals(void) {\n");
    code += decls;
    code += body;
    code += "}\n\n";
    // As after a function: the initializers' statements were written under
    // their Goose lines, and what follows (gs_program_init, main) is not.
    if (linedirs) Append(code, LINE_RESET, "\n");
    srcline = Line {};
}

// x, a pure expression, as a value of index or bound type t: checked here
// to be below (at most, for a bound) the length of the array t names (§3.11).
inline string CodeGen::IndexTypeCheck(const string &x, TypeExpr *t, Line ln) {
    auto n = GlobalLenLv(t->ix->arr);
    auto loc = LocArgs(ln, AB_CONVERSION);
    if (!t->ix->upto) return Checked("int64_t", IndexCheck(x, n, loc));
    return Checked("int64_t", cat("(uint64_t)(", x, ") <= (uint64_t)(", n, ") ? (", x,
                                  ") : (gs_idxfail((int64_t)(", x, "), (", n, "), ", loc,
                                  "), (int64_t)0)"));
}

// The null of optional index type t (§3.11).
inline string CodeGen::IndexNullX(TypeExpr *t) {
    return cat("((", IntCT(t->intstorage), ")", IndexNull(t->intstorage), "ull)");
}

// A `u32 in? a` of a grow-only array names every element a may have only
// while a's stack has no room for 2^32 of them. The reservation is the C
// preprocessor's to know (EmitRelRangeCheck).
inline void CodeGen::EmitIndexOptLimits(string &out) {
    set<VarDef *> seen;
    for (auto t : ast.alltypes) {
        if (!IsIndexOpt(t) || t->intstorage != IS_U32 || !t->ix->arr) continue;
        auto at = t->ix->arr->type;
        if (!at || !IsArrayKind(at, A_GROW) || !seen.insert(t->ix->arr).second) continue;
        auto size = std::max<int64_t>(FixedSize(at->arr->sub), 1);
        Append(out, "#if GS_STACK_RESERVE / ", size, " > 0xffffffffull\n#error \"u32 in? ",
               t->ix->arr->name, " has no value left for null: ", t->ix->arr->name,
               " may grow past 2^32 - 1 elements in a stack of GS_STACK_RESERVE bytes; make it "
               "a u64 in? (goose_spec.md 3.11)\"\n#endif\n");
    }
}

// A resizable global's receiving lvalue: its header's count, or the
// whole frame object. For a fixed-size global array (index types), its
// compile-time length constant.
inline string CodeGen::GlobalLenLv(VarDef *d) {
    if (d->type && IsArrayKind(d->type, A_FIXED)) return IntStr(ArrSize(d->type->arr));
    return RzLenLv(d->type, gnames[d]);
}

inline void CodeGen::InitGlobalStack(VarDef *d) {
    auto stk = gstks[d];
    globalregions++;
    L("gs_stack_init(", stk, ");");
    if (IsResz(d->type) && IsFrameObj(d->type)) {
        // The tail header is set when the value is constructed.
    } else if (IsResz(d->type)) {
        L(gnames[d], ".base = ", Top(stk), ";");
        L(gnames[d], ".len = 0;");
    } else {
        L(gnames[d], " = ", Top(stk), ";");
    }
    if (d->reusable) {
        auto &p = gpools[d];
        globalregions++;
        L("gs_stack_init(", p.second, ");");
        L(p.first, ".base = ", Top(p.second), ";");
        L(p.first, ".len = 0;");
    }
}

inline void CodeGen::EmitProgramInit() {
    Append(data, DataLinkage(), "int gs_program_initialized;\n");
    // What an export's wrapper admits a call on (§7.11): 0 on a thread other
    // than the one the program started on, 1 there while no Goose code runs,
    // 2 while Goose code runs on the thread. Only 1 does: the export enters
    // at gs_sp 0, over stacks whose tops running Goose code may hold in
    // locals, and on a worker's block it may not even have its stacks.
    Append(data, DataLinkage(), "GS_TLS int gs_entry_state;\n");
    // Every function is emitted by now, so the counts are final: the main
    // program's stacks, and the most regions it and any one worker hold.
    // The worker thunks follow, each opening its program's block.
    BoundStacks();
    auto mainstacks = ProgramStacks(MainRoots(), true);
    auto mainsf = ast.MainFunction();
    CheckStackLimit("the main program", mainstacks, mainsf ? mainsf->line : Line {});
    int64_t workerregions = 0;
    for (auto &[name, sp] : WorkerEntries()) {
        auto stacks = ProgramStacks({ sp });
        CheckStackLimit(cat("thread program ", name), stacks, sp->sf->line);
        EmitThreadThunk(sp, stacks);
        workerregions = std::max(workerregions, stacks + thunkregions[sp]);
    }
    Append(code, "static void gs_program_init(int argc, char **argv) {\n"
                 "    if (gs_program_initialized) return;\n"
                 "    gs_rt_init(argc, argv, ", mainstacks, ", ", mainstacks + globalregions,
           ", ", workerregions, ");\n");
    // The shared libraries' functions, before a global's initializer could
    // call one: on the main thread, before any worker exists, so the
    // pointers are written once here and read thereafter without
    // synchronization. A failure to open a library or find a symbol is a
    // runtime error naming it (spec §7.10).
    auto dllibs = DlLibs();
    for (auto sp : usedexterns) dlbinds += !sp->sf->dylib.empty();
    if (!dllibs.empty())
        Append(code, "    gs_dl_bind(gs_dllibs, ", dllibs.size(), ", gs_dlbinds, ", dlbinds,
               ");\n");
    // The queues, before anything that could use one runs.
    vector<string> qnames;
    for (auto &[m, q] : queues) qnames.push_back(q);
    sort(qnames.begin(), qnames.end());
    for (auto &q : qnames) Append(code, "    gs_qinit(&", q, ");\n");
    Append(code, "    gs_entry_state = 2;\n    gs_gl = &gs_globals_main;\n    gs_init_globals();\n");
    Append(code, "    gs_program_initialized = 1;\n}\n\n");
    // A C host starts the program here: its globals, then fn main() if there
    // is one, which may call the exports and can hold the host's own setup.
    // It ends the program with goose_exit, which gives back what the start
    // took (the data stack regions, the queues, the runtime's handling of
    // faults), so that goose_init can start a program in the process again:
    // this one, or another build of it that a host reloads.
    if (library) {
        auto hostexport = sharedlibrary
            ? "#ifdef _WIN32\n__declspec(dllexport)\n#endif\n" : "";
        Append(code, hostexport, "void goose_init(int argc, char **argv) {\n"
                     "    if (gs_program_initialized) return;\n"
                     "    GS_SIMD_REQUIRE();\n    gs_program_init(argc, argv);\n",
                     MainCall(), "    gs_entry_state = 1;\n}\n\n");
        Append(code, hostexport, "void goose_exit(void) {\n"
                     "    if (!gs_program_initialized) return;\n"
                     "    gs_entry_state = 0;\n"
                     "    gs_rt_stop();\n"
                     "    gs_aligned_free(gs_stks);\n"
                     "    gs_stks = NULL;\n"
                     "    gs_nstks = 0;\n");
        for (auto &q : qnames) Append(code, "    gs_qfree(&", q, ");\n");
        Append(code, "    gs_program_initialized = 0;\n}\n\n");
    }
}

// The statement that runs fn main(), or nothing for a library without one.
inline string CodeGen::MainCall() {
    auto mainsf = ast.MainFunction();
    if (!mainsf || mainsf->specs.empty() || !sinfo.count(mainsf->specs[0])) return "";
    auto &mi = sinfo[mainsf->specs[0]];
    return cat("    ", mi.cname, "(", mi.needssp ? "0" : "", ");\n");
}

inline void CodeGen::EmitExports() {
    auto hostexport = sharedlibrary
        ? "#ifdef _WIN32\n__declspec(dllexport)\n#endif\n" : "";
    auto refusal = false;
    for (auto sf : ast.functions) {
        if (!sf->isexport) continue;
        if (sf->specs.size() != 1 || !sinfo.count(sf->specs[0]))
            Fail(sf->line, cat("export fn ", sf->name, " has no emitted specialization"));
        auto sp = sf->specs[0];
        auto &si = sinfo[sp];
        auto returnslice = !sp->rets.empty() && sp->rets[0]->kind == TY_SLICE;
        string params, args;
        vector<string> argv;
        for (size_t i = 0; i < sp->argtypes.size(); i++) {
            auto arg = Unique(cat("gs_export_arg", i));
            if (sf->params[i].isdistinct)
                Append(exportprotos, "/* distinct: no other argument may reach storage reachable from ",
                       arg, ", even indirectly. */\n");
            Append(params, params.empty() ? "" : ", ", CT(sp->argtypes[i]), " ", arg);
            // The host passes by C value; a parameter the callee takes by
            // pointer gets the wrapper's own copy (PtrAbi).
            if (PtrAbi(sp->argtypes[i])) argv.push_back(cat("&", arg));
            else PushArg(argv, sp->argtypes[i], IsPoolParam(sp, i), arg);
        }
        // A result the callee writes through an out-pointer lands in a local
        // the wrapper returns by C value.
        auto outres = !sp->rets.empty() && !returnslice && si.cret != 0
                      ? Unique("gs_export_result") : string();
        if (!outres.empty()) argv.push_back(cat("&", outres));
        for (auto &a : argv) Append(args, args.empty() ? "" : ", ", a);
        auto outlen = Unique("gs_export_len");
        if (returnslice) Append(params, params.empty() ? "" : ", ", "gs_i64 *", outlen);
        if (params.empty()) params = "void";
        if (!args.empty() && si.needssp) args += ", ";
        if (si.needssp) args += "0";
        auto ret = sp->rets.empty() ? string("void")
                   : returnslice ? string("const uint8_t *") : CT(sp->rets[0]);
        Append(exportprotos, ret, " ", sf->cname, "(", params, ");\n");
        if (!refusal) {
            refusal = true;
            Append(code, "static GS_NORETURN void gs_export_refused(const char *reentered) {\n"
                         "    if (!gs_program_initialized)\n"
                         "        gs_panic(\"goose_init must be called before exported functions\");\n"
                         "    if (!gs_entry_state)\n"
                         "        gs_panic(\"exported functions must be called on the thread the "
                         "program started on (goose_init's)\");\n"
                         "    gs_panic(reentered);\n"
                         "}\n\n");
        }
        Append(code, hostexport, ret, " ", sf->cname, "(", params, ") {\n"
                     "    if (gs_entry_state != 1)\n"
                     "        gs_export_refused(\"export fn ", sf->name, " was called by C that "
                     "Goose code called, before it returned; only a C host may call an export, "
                     "between its calls into Goose\");\n"
                     "    gs_entry_state = 2;\n");
        if (returnslice) {
            auto value = Unique("gs_export_result");
            Append(code, "    if (!", outlen,
                   ") gs_panic(\"exported slice length pointer is null\");\n");
            Append(code, "    ", CT(sp->rets[0]), " ", value, " = ", si.cname, "(", args,
                   ");\n"
                   "    gs_entry_state = 1;\n"
                   "    *", outlen, " = ", value, ".len;\n"
                   "    return (const uint8_t *)", value, ".data;\n");
        } else if (sp->rets.empty()) {
            Append(code, "    ", si.cname, "(", args, ");\n    gs_entry_state = 1;\n");
        } else if (!outres.empty()) {
            Append(code, "    ", CT(sp->rets[0]), " ", outres, ";\n",
                   "    ", si.cname, "(", args, ");\n",
                   "    gs_entry_state = 1;\n"
                   "    return ", outres, ";\n");
        } else {
            auto value = Unique("gs_export_result");
            Append(code, "    ", CT(sp->rets[0]), " ", value, " = ", si.cname, "(", args, ");\n",
                   "    gs_entry_state = 1;\n"
                   "    return ", value, ";\n");
        }
        Append(code, "}\n\n");
    }
}

inline string CodeGen::ExportHeader() {
    // The scalar aliases as the runtime defines them (runtime.h), which the
    // exported signatures and the type definitions spell their scalars by;
    // a host's unit that has them already may repeat them.
    string header = "#pragma once\n#include <stdint.h>\n"
                    "#if (defined(__GNUC__) || defined(__clang__)) && !defined(__TINYC__)\n"
                    "#define GS_ALIGN1 __attribute__((aligned(1)))\n"
                    "#else\n#define GS_ALIGN1\n#endif\n"
                    "typedef int16_t gs_i16 GS_ALIGN1;\n"
                    "typedef int32_t gs_i32 GS_ALIGN1;\n"
                    "typedef int64_t gs_i64 GS_ALIGN1;\n"
                    "typedef uint16_t gs_u16 GS_ALIGN1;\n"
                    "typedef uint32_t gs_u32 GS_ALIGN1;\n"
                    "typedef uint64_t gs_u64 GS_ALIGN1;\n"
                    "typedef float gs_f32 GS_ALIGN1;\n"
                    "typedef double gs_f64 GS_ALIGN1;\n"
                    "typedef struct gs_stack gs_stack;\n"
                    "#pragma pack(push, 1)\n";
    header += tdecls;
    header += "#pragma pack(pop)\n\n";
    header += "#ifdef __cplusplus\nextern \"C\" {\n#endif\n"
              "void goose_init(int argc, char **argv);\n"
              "void goose_exit(void);\n";
    header += exportprotos;
    header += "#ifdef __cplusplus\n}\n#endif\n";
    return header;
}

inline void CodeGen::EmitMain() {
    // The raise is the runtime's, before gs_program_init records the stack
    // bounds. On Linux the generated main is what a built executable runs;
    // a JIT run of this same main does it again, after goose's own main.
    Append(code, "int main(int argc, char **argv) {\n    GS_SIMD_REQUIRE();\n"
                 "    gs_raise_main_stack();\n    gs_program_init(argc, argv);\n",
           MainCall(), "    gs_rt_stats();\n    return 0;\n}\n");
}

// ------------------------------------------------------------------
// par for (§11.3, implementation.md §6.16). The body of a `par for`
// becomes a function of a chunk of the loop's range (EmitParBody): the
// variables it captures reach it as a nested function's free variables do,
// so VarLoc spells them as it would there, and the chunk's bounds, the
// sequence it walks and the range's start come first. The loop itself
// evaluates its range or sequence once, packs those and the free-variable
// arguments into an environment struct, and hands the runtime's pool a
// thunk that unpacks it (GenParFork). The body is stackless: it owns no
// data stack, and the checker admitted no local that would need one.
//
// A loop with a float reduction (a `reduce var`, §11.3) is outlined the
// same way whether `par` or not: its range is cut into at most GS_RED_BLOCKS
// blocks of equal share, the thunk's range is the block indices, and the
// body accumulates a block's iterations in GS_RED_LANES lanes by their
// position in it, folding the lanes in order into the block's value; the
// fork folds the blocks' values in order into the variable. The shape
// depends on the range alone, so the result is the same whatever the chunk
// count and the same for `simd for` as for `par for`. Multiple updates in
// one iteration accumulate in a lane before reaching the initial value. In a
// `simd for` or `par simd for` vectors run the lanes (Spmd::Emit).

inline void CodeGen::FindParLoops(FnSpec *owner, Node *n) {
    if (!n) return;
    if (auto fl = Is<ForLoop>(n); fl && !fl->reductions.empty()) {
        // An integer whose accumulations are all gone, being in code that
        // does not run, is no capture of the body's any more. A float's shape
        // is the range's whatever is left of it: the blocks' zeros can still
        // change the sign of the variable's.
        set<const VarDef *> named;
        function<void(Node *)> walk = [&](Node *m) {
            if (!m) return;
            if (auto id = Is<Ident>(m)) named.insert(id->vdef);
            RunChildren(m, walk);
        };
        walk(fl->body);
        std::erase_if(fl->reductions, [&](auto &x) {
            return x.first->type->kind != TY_FLT && !named.count(x.first);
        });
    }
    if (auto fl = Is<ForLoop>(n); fl && fl->Outlined() && !fl->parspec) {
        ParLoop pl;
        pl.loop = fl;
        pl.owner = owner;
        auto sf = make_unique<SFunction>();
        parnames.push_back(cat(owner->sf->name, "_par"));
        sf->name = sf->qname = parnames.back();
        sf->ns = owner->sf->ns;
        sf->line = fl->line;
        sf->isnested = true;
        sf->outer = owner->sf;
        auto sp = make_unique<FnSpec>();
        sp->sf = sf.get();
        sp->lexparent = owner;
        sp->body = fl->body;
        sp->live = true;
        sp->retsknown = true;
        sp->id = (int)ast.fnspecs.size() + (int)parloops.size();
        pl.spec = fl->parspec = sp.get();
        // The iteration's own variables: the binders and what the body
        // declares (not what it merely names), which CollectSpecs then
        // tells from the captures.
        function<void(VarDef *)> own = [&](VarDef *v) {
            if (!v) return;
            v->ownerspec = sp.get();
            for (auto c : v->components) own(c);
        };
        own(fl->vdef);
        own(fl->idxdef);
        function<void(Node *)> walk = [&](Node *m) {
            if (!m) return;
            if (auto vd = Is<VarDecl>(m)) for (auto d : vd->defs) own(d);
            if (auto il = Is<ForLoop>(m)) { own(il->vdef); own(il->idxdef); }
            if (auto me = Is<MatchExpr>(m)) for (auto &arm : me->arms) own(arm.binder);
            if (auto c = Is<Call>(m)) for (auto fp : c->fvparams) own(fp);
            RunChildren(m, walk);
        };
        walk(fl->body);
        parsfs.push_back(std::move(sf));
        parspecs.push_back(std::move(sp));
        parloopof[fl] = parloops.size();
        parloops.push_back(pl);
        FindParLoops(pl.spec, fl->iter);
        FindParLoops(pl.spec, fl->body);
        return;
    }
    RunChildren(n, [&](Node *ch) { FindParLoops(owner, ch); });
}

// The declarations of a C parameter list, each as (type, name).
static vector<pair<string, string>> SplitParams(const string &params) {
    vector<pair<string, string>> out;
    if (params == "void") return out;
    for (size_t b = 0; b <= params.size();) {
        auto e = std::min(params.find(',', b), params.size());
        auto nb = e;
        while (nb > b && (isalnum((unsigned char)params[nb - 1]) || params[nb - 1] == '_')) nb--;
        auto decl = string_view(params).substr(b, e - b);
        out.push_back({ string(decl.substr(0, nb - b)), string(decl.substr(nb - b)) });
        b = e + 1;
        while (b < params.size() && params[b] == ' ') b++;
    }
    return out;
}

// An owned partition is invariant (§11.3), but evaluating its expression
// may itself abort. Read only captured variables and struct fields, never
// a reference narrowed by a guard in the body. The partition check may
// then run even if a branch skips the call. The index check stays there.
inline CodeGen::ChunkScope::ChunkScope(CodeGen &_cg, ForLoop *x, const string &lo, const string &hi,
                                       const function<bool(Node *)> &uniform) : cg(_cg) {
    if (!x->par) return;
    auto index = x->iterkind == IK_ARRAY || x->iterkind == IK_SLICE ? x->idxdef : x->vdef;
    if (!index) return;
    auto path = [&](Node *n, FieldPath &p) {
        while (auto d = Is<Dot>(n)) {
            if (!d->IsField()) return false;
            p.second.push_back(d->fieldidx);
            n = d->obj;
        }
        auto id = Is<Ident>(n);
        if (!id || !id->vdef) return false;
        p.first = id->vdef;
        auto t = p.first->type;
        for (auto i = p.second.rbegin(); i != p.second.rend(); ++i) {
            if (IsPlainRef(t)) t = t->ref->sub;
            if (t->kind != TY_STRUCT) return false;
            t = cg.SI(t)->ftypes[(size_t)*i];
        }
        if (IsPlainRef(t)) t = t->ref->sub;
        return t->kind == TY_ARRAY || t->kind == TY_SLICE;
    };
    set<pair<FieldPath, FieldPath>> seen;
    function<void(Node *)> walk = [&](Node *n) {
        if (!n) return;
        if (auto c = Is<Call>(n); c && c->ownedchunk) {
            auto an = c->ArgNodes();
            auto k = Is<Ident>(an[2]);
            FieldPath a, b;
            if (k && k->vdef == index && path(an[0], a) && path(an[1], b) &&
                (!uniform || uniform(c))) {
                if (cg.checkedchunks.insert(c).second && !x->Outlined()) local.push_back(c);
                if (!seen.emplace(a, b).second) return;
                if (seen.size() == 1) {
                    cg.L("if (", lo, " < (", hi, ")) {");
                    cg.ind++;
                }
                auto av = cg.ArrayView(cg.RecvLoc(an[0]));
                auto bv = cg.ArrayView(cg.RecvLoc(an[1]));
                cg.L("gs_chunk_bounds(", av.len, ", (const gs_i64 *)(", bv.elems, "), ", bv.len,
                     ", ", cg.LocArgs(c->line, AB_CHUNK), ");");
                return;
            }
        }
        RunChildren(n, walk);
    };
    walk(x->body);
    if (!seen.empty()) {
        cg.ind--;
        cg.L("}");
    }
}

inline void CodeGen::GenParFork(ForLoop *x) {
    auto it = parloopof.find(x);
    if (it == parloopof.end())
        Fail(x->line, cat("a ", TypeCheck::ParName(x), " outside a function body is not supported"));
    auto &pl = parloops[it->second];
    auto bs = pl.spec;
    auto &bi = sinfo[bs];
    if (reportaborts) pl.within = Bodies();
    auto parloop = (x->par & PF_PAR) != 0;
    auto blocked = x->HasFloatReduction();
    if (parloop) usespar = true;
    auto range = x->iterkind == IK_RANGE || x->iterkind == IK_COUNT;
    // The range or the sequence, evaluated once, here (§6.5).
    // The pool orders its endpoints as i64. Flipping the sign bit maps
    // the full u64 domain to that order without changing any distance.
    auto bias = range && x->iter->exprtype->intstorage == IS_U64;
    string lo = bias ? "INT64_MIN" : "0", hi, seq, seqct;
    if (range) {
        auto endpoint = [&](const string &s) {
            return bias ? cat("(int64_t)((uint64_t)(", s, ") ^ (1ULL << 63))")
                        : cat("(int64_t)(", s, ")");
        };
        auto r = Is<RangeExpr>(x->iter);
        if (r) {
            auto lx = GenX(r->lo);
            lo = T();
            L("int64_t ", lo, " = ", endpoint(lx), ";");
        }
        auto hx = GenX(r ? r->hi : x->iter);
        hi = T();
        L("int64_t ", hi, " = ", endpoint(hx), ";");
    } else {
        auto lv = GenLoc(x->iter);
        if (lv.t->kind == TY_REF) DerefLoc(lv);
        auto v = ArrayView(lv);
        seqct = IsFix(v.elem) && !IsBytesT(v.elem) ? cat(CT(v.elem), " *") : string("uint8_t *");
        seq = T();
        L(seqct, seq, " = (", seqct, ")(", v.elems, ");");
        hi = T();
        L("int64_t ", hi, " = ", v.len, ";");
    }
    ChunkScope checks(*this, x, lo, hi);
    // A float reduction's loop runs over blocks: the range's length and the
    // block count cut it in the body (EmitParBody).
    string len, blocks;
    if (blocked) {
        len = T();
        L("uint64_t ", len, " = ", hi, " > ", lo, " ? (uint64_t)", hi, " - (uint64_t)", lo, " : 0;");
        blocks = T();
        L("int64_t ", blocks, " = ", len, " < GS_RED_BLOCKS ? ", len, " : GS_RED_BLOCKS;");
    }
    // The environment: the chunk's parameters, then the free variables as
    // the body declares them (the same list, the names SigParams gives a
    // prototype), but for a float reduction's variable, which the body
    // accumulates as its lane and whose block values come as an array.
    vector<pair<string, string>> frees;
    for (auto &p : SplitParams(SigParams(bs, false))) {
        auto i = p.second.compare(0, 2, "fv") == 0 ? atoi(p.second.c_str() + 2) : -1;
        if (i >= 0 && i < (int)bi.freevars.size() && FloatReduction(x, bi.freevars[i])) continue;
        frees.push_back(p);
    }
    if (!pl.declared) {
        pl.declared = true;
        pl.env = Unique(cat("gs_par_env_", bi.cname));
        pl.thunk = Unique(cat("gs_par_thunk_", bi.cname));
        string members = "    int64_t gs_base;\n    void *gs_gl;\n", call = "lo, hi, e->gs_base";
        string params = "int64_t gs_lo, int64_t gs_hi, int64_t gs_base";
        if (blocked) {
            Append(members, "    uint64_t gs_n;\n    int64_t gs_nb;\n");
            call += ", e->gs_n, e->gs_nb";
            params += ", uint64_t gs_n, int64_t gs_nb";
        }
        if (!range) {
            Append(members, "    ", seqct, "gs_seq;\n");
            call += ", e->gs_seq";
            Append(params, ", ", seqct, "gs_seq");
        }
        // A reduction's chunk takes its accumulator in place of the
        // variable: fv<i> is the i-th free variable's parameter (SigParams).
        for (size_t i = 0; i < frees.size(); i++) {
            auto &[t, n] = frees[i];
            Append(members, "    ", t, n, ";\n");
            Append(params, ", ", t, n);
            auto k = -1;
            for (size_t r = 0; r < x->reductions.size(); r++)
                if (n == cat("fv", FreeVarIndex(bi, x->reductions[r].first))) k = (int)r;
            if (k >= 0) Append(call, ", &e->gs_red", k, "[chunk]");
            else Append(call, ", e->", n);
        }
        for (size_t r = 0; r < x->reductions.size(); r++) {
            auto ct = CT(x->reductions[r].first->type);
            if (FloatReduction(x, x->reductions[r].first)) {
                Append(members, "    ", ct, " gs_blk", r, "[GS_RED_BLOCKS];\n");
                Append(params, ", ", ct, " *gs_blk", r);
                Append(call, ", e->gs_blk", r);
            } else {
                Append(members, "    ", ct, " gs_red", r, "[GS_PAR_MAXCHUNKS];\n");
            }
        }
        Append(data, "struct ", pl.env, " {\n", members, "};\n");
        Append(protos, FnLinkage(), "void ", bi.cname, "(", params, ");\n");
        Append(protos, FnLinkage(), "void ", pl.thunk, "(int64_t, int64_t, int64_t, void *);\n");
        // The thunk runs on a pool thread: the program instance is the
        // forker's (§11.2; gs_gl is thread-local where the program has
        // workers, and main's one instance otherwise).
        Append(code, FnLinkage(), "void ", pl.thunk, "(int64_t lo, int64_t hi, int64_t chunk, void *p) {\n"
                     "    struct ", pl.env, " *e = (struct ", pl.env, " *)p;\n"
                     "    (void)chunk;\n    gs_gl = e->gs_gl;\n    ", bi.cname, "(", call, ");\n}\n\n");
    }
    auto env = T();
    L("struct ", pl.env, " ", env, ";");
    L(env, ".gs_base = ", lo, ";");
    L(env, ".gs_gl = gs_gl;");
    if (!range) L(env, ".gs_seq = ", seq, ";");
    if (blocked) {
        L(env, ".gs_n = ", len, ";");
        L(env, ".gs_nb = ", blocks, ";");
    }
    vector<string> args;
    // Even a read-only capture has an observable address: a slice the body
    // stores in an output element can outlive the chunk's call frame.
    for (auto fv : bi.freevars)
        if (!FloatReduction(x, fv)) EmitFvArg(fv, args);
    if (args.size() != frees.size())
        Fail(x->line, "internal: a par for's environment and its body's parameters disagree");
    for (size_t i = 0; i < args.size(); i++) L(env, ".", frees[i].second, " = ", args[i], ";");
    // The thunk's range: the iterations, or a float reduction's blocks.
    auto flo = blocked ? string("0") : lo, fhi = blocked ? blocks : hi;
    // Reductions (§11.3). An integer's: every chunk accumulates from the
    // operator's identity into an element of its own, and the join folds
    // them in chunk order, so the result is the sequential loop's whatever
    // the chunk count. A float's: every block does, and the join folds the
    // blocks in order, a shape the chunk count does not enter.
    string chunks;
    auto ints = false;
    for (auto &[vd, op] : x->reductions) ints = ints || vd->type->kind != TY_FLT;
    if (ints) {
        chunks = T();
        if (parloop) {
            // One declaration, as -g gathers those at the top of the function.
            L("int64_t ", chunks, " = 1;");
            L("#if GS_PAR");
            L(chunks, " = gs_par_chunks(", flo, ", ", fhi, ");");
            L("#endif");
        } else {
            L("int64_t ", chunks, " = 1;");
        }
    }
    for (size_t r = 0; r < x->reductions.size(); r++) {
        auto [vd, op] = x->reductions[r];
        auto flt = vd->type->kind == TY_FLT;
        auto c = T();
        L("for (int64_t ", c, " = 0; ", c, " < ", flt ? blocks : chunks, "; ", c, "++) ", env,
          flt ? ".gs_blk" : ".gs_red", r, "[", c, "] = ", ReduceIdentity(op, vd->type), ";");
    }
    // The body is another C function, which reads an array's count and its
    // stack's top from memory: what this function holds of them in locals
    // is written back ahead of the fork, as ahead of a call (EmitSpecInvoke),
    // whichever of them the body reaches.
    MarkFlush();
    if (parloop) {
        L("#if GS_PAR");
        L("gs_par_for(", pl.thunk, ", &", env, ", ", flo, ", ", fhi, ");");
        L("#else");
        L(pl.thunk, "(", flo, ", ", fhi, ", 0, &", env, ");");
        L("#endif");
    } else {
        // A `simd for` with a float reduction: the same shape, on this thread.
        L(pl.thunk, "(", flo, ", ", fhi, ", 0, &", env, ");");
    }
    MarkReload();
    for (size_t r = 0; r < x->reductions.size(); r++) {
        auto [vd, op] = x->reductions[r];
        auto flt = vd->type->kind == TY_FLT;
        auto loc = VarLoc(vd).s;
        auto c = T();
        auto fold = ReduceFold(op, vd->type, loc, cat(env, flt ? ".gs_blk" : ".gs_red", r, "[", c, "]"),
                               x->line);
        L("for (int64_t ", c, " = 0; ", c, " < ", flt ? blocks : chunks, "; ", c, "++) ", loc, " = (",
          CT(vd->type), ")(", fold, ");");
        // C compiler bug workaround [msvc-dead-loop-guard]: cl 19.51 does not
        // compile two of these loops in a row where the first result is not used.
        L("GS_MSVC_BUG_LOOP_END");
    }
}

// The position of a free variable in the body's list: its C parameter is fv<i>.
inline int CodeGen::FreeVarIndex(const SpecInfo &si, const VarDef *v) {
    for (size_t i = 0; i < si.freevars.size(); i++) if (si.freevars[i] == v) return (int)i;
    return -1;
}

inline void CodeGen::EmitParBody(ParLoop &pl) {
    auto x = pl.loop;
    auto sp = pl.spec;
    curspec = sp;
    curinfo = &sinfo[sp];
    emiter = false;
    ResetFnState();
    spexpr = "0";
    FindRefAliases(sp);
    markers = true;
    PushSc(SC_FN);
    auto blocked = x->HasFloatReduction();
    auto frees = SigParams(sp, true);
    if (blocked) {
        // A float reduction's variable is the lane the body accumulates, not
        // a parameter (GenParFork drops it from the environment the same way).
        string kept;
        for (auto &p : SplitParams(frees)) {
            auto lane = false;
            for (auto &[vd, op] : x->reductions)
                lane = lane || (vd->type->kind == TY_FLT && p.second == LocalName(vd));
            if (!lane) Append(kept, kept.empty() ? "" : ", ", p.first, p.second);
        }
        frees = kept.empty() ? "void" : kept;
    }
    auto range = x->iterkind == IK_RANGE || x->iterkind == IK_COUNT;
    auto elem = range ? nullptr : x->iter->exprtype->kind == TY_REF
                                      ? x->iter->exprtype->ref->sub : x->iter->exprtype;
    if (elem && elem->kind == TY_REF) elem = elem->ref->sub;
    if (elem) elem = elem->kind == TY_ARRAY ? elem->arr->sub : elem->sub;
    auto typedelems = elem && !IsBytesT(elem) && IsFix(elem);
    string params = "int64_t gs_lo, int64_t gs_hi, int64_t gs_base";
    if (blocked) Append(params, ", uint64_t gs_n, int64_t gs_nb");
    if (!range) Append(params, ", ", typedelems ? cat(CT(elem), " *") : string("uint8_t *"), "gs_seq");
    if (frees != "void") Append(params, ", ", frees);
    if (blocked)
        for (size_t r = 0; r < x->reductions.size(); r++)
            if (x->reductions[r].first->type->kind == TY_FLT)
                Append(params, ", ", CT(x->reductions[r].first->type), " *gs_blk", r);
    auto iv = LocalName(x->vdef);
    auto ix = x->idxdef ? LocalName(x->idxdef) : "";
    auto et = x->vdef->type;
    ViewScope vs(*this, x->hoistrefs, x->hoistfields);
    // A chunk's integer reductions, each in a local until its loop is done.
    std::optional<ReduceLocals> accs;
    accs.emplace(*this, x);
    auto header = string("for (int64_t gs_i = gs_lo; gs_i < gs_hi; gs_i++) {");
    auto atloop = body.size(), atblock = size_t(0), atinit = size_t(0), endinit = size_t(0);
    auto isflt = [&](size_t r) { return x->reductions[r].first->type->kind == TY_FLT; };
    auto perlane = [&](const function<string(size_t)> &what) {
        // The usual count as a constant one, which the C compiler unrolls.
        for (auto n : { "GS_RED_LANES", "gs_used" }) {
            L(n[0] == 'G' ? "if (gs_used == GS_RED_LANES) {" : "} else {");
            for (size_t r = 0; r < x->reductions.size(); r++)
                if (isflt(r)) L("    for (gs_j = 0; gs_j < ", n, "; gs_j++) ", what(r), ";");
        }
        L("}");
    };
    auto initlanes = [&]() {
        perlane([&](size_t r) {
            auto [vd, op] = x->reductions[r];
            return cat("gs_lane", r, "[gs_j] = ", ReduceIdentity(op, vd->type));
        });
    };
    if (blocked) {
        // Over the blocks [gs_lo, gs_hi): block b is its equal share
        // [gs_s, gs_e) of the range, the first gs_n % gs_nb blocks one
        // iteration longer, accumulated in GS_RED_LANES lanes by position,
        // lane k taking the iterations gs_s + k, gs_s + k + GS_RED_LANES, ...
        // The division is inside the loop, which runs only where there is a
        // block, so gs_nb is not zero.
        L("for (int64_t gs_b = gs_lo; gs_b < gs_hi; gs_b++) {");
        ind++;
        L("uint64_t gs_q = gs_n / gs_nb;");
        L("int64_t gs_r = (int64_t)(gs_n % gs_nb);");
        L("int64_t gs_s = (int64_t)(gs_base + gs_b * gs_q + (gs_b < gs_r ? gs_b : gs_r));");
        L("int64_t gs_e = gs_s + gs_q + (gs_b < gs_r ? 1 : 0);");
        L("int gs_j;");
        atblock = body.size();
        // A block of fewer iterations leaves the other lanes at the identity,
        // which changes no fold.
        L("int gs_used = gs_e - gs_s < GS_RED_LANES ? (int)(gs_e - gs_s) : GS_RED_LANES;");
        for (size_t r = 0; r < x->reductions.size(); r++) {
            if (!isflt(r)) continue;
            auto [vd, op] = x->reductions[r];
            L(CT(vd->type), " gs_lane", r, "[GS_RED_LANES];");
        }
        atinit = body.size();
        initlanes();
        endinit = body.size();
        L("int64_t gs_i0 = gs_s;");
        header = "for (int64_t gs_k = 0; gs_k < gs_cnt; gs_k++) {";
    }
    auto unbias = [&](const char *s) {
        return range && x->iter->exprtype->intstorage == IS_U64
                   ? cat("((uint64_t)", s, " ^ (1ULL << 63))") : string(s);
    };
    auto bind = [&]() {
        if (blocked) {
            L("int64_t gs_i = gs_i0 + gs_k;");
            for (size_t r = 0; r < x->reductions.size(); r++) {
                auto vd = x->reductions[r].first;
                if (vd->type->kind == TY_FLT)
                    L(CT(vd->type), " *", LocalName(vd), " = &gs_lane", r, "[gs_k];");
            }
        }
        if (range) {
            // The counter is the chunk's; the binder has the range's type.
            L(CT(et), " ", iv, " = (", CT(et), ")", unbias("gs_i"), ";");
            if (!ix.empty()) L("int64_t ", ix, " = (int64_t)((uint64_t)gs_i - (uint64_t)gs_base);");
            return;
        }
        if (!ix.empty()) {
            if (x->idxdef->type->intstorage != IS_I64)
                L(CT(x->idxdef->type), " ", ix, " = (", CT(x->idxdef->type), ")gs_i;");
            else
                L("int64_t ", ix, " = gs_i;");
        }
        auto esz = FixedSize(elem);
        string el = typedelems ? cat("gs_seq[gs_i]")
                               : cat("(*(", CT(elem), " *)(gs_seq + gs_i * ", esz, "))");
        if (elem->kind == TY_REF) {
            // An element that is a reference binds as the one it holds.
            Loc loc;
            loc.t = elem;
            loc.s = cat("((uint8_t *)&", el, ")");
            auto val = LoadLoc(loc, et, x->line);
            L(CT(et), " ", iv, " = ", val, ";");
        } else if (!x->vdef->copybind) {
            L(CT(et), " ", iv, " = &", el, ";");
        } else {
            FixedLocal(et, iv, el, true);
            vnames[x->vdef] = iv;
        }
    };
    // A `par simd for`: the chunk's iterations in lanes where the body allows
    // (codegen_spmd.h), as a `simd for`'s are in the function that holds it
    // (ForLoop::CgStmt). Over a range the counter is the binder, at the
    // range's own type, which a chunk's bounds fit as the range's do; over a
    // sequence it is the index into gs_seq. A chunk starts where the fork cut
    // it, so neither counter starts at zero.
    string lowered;  // Under which condition vectors run the loop, or "".
    // Lane gs_j of a float reduction is one iteration's, the next of block
    // gs_b, which has gs_left to come and whose value so far is gs_cur<r>.
    spmdtake = [&](const string &n) {
        L("for (gs_j = 0; gs_j < ", n, "; gs_j++) {");
        ind++;
        for (size_t r = 0; r < x->reductions.size(); r++)
            if (isflt(r)) {
                auto [vd, op] = x->reductions[r];
                auto cur = cat("gs_cur", r), ct = CT(vd->type);
                L(cur, " = (", ct, ")(", ReduceFold(op, vd->type, cur, cat("gs_lane", r, "[gs_j]"), x->line), ");");
            }
        L("if (--gs_left == 0) {");
        for (size_t r = 0; r < x->reductions.size(); r++)
            if (isflt(r)) {
                L("    gs_blk", r, "[gs_b] = gs_cur", r, ";");
                L("    gs_cur", r, " = ", ReduceIdentity(x->reductions[r].second, x->reductions[r].first->type), ";");
            }
        L("    gs_b++;");
        L("    gs_left = (int64_t)gs_q + (gs_b < gs_r ? 1 : 0);");
        L("}");
        ind--;
        L("}");
    };
    // The iterations of a chunk, or of a block a row of its lanes at a time;
    // `cond` is the condition of the vectors ahead of them.
    auto scalar = [&](const string &head, const string &cond = {}) {
        if (blocked) {
            L("for (; gs_i0 < gs_e;) {");
            ind++;
            L("int64_t gs_cnt = gs_e - gs_i0 < GS_RED_LANES ? gs_e - gs_i0 : GS_RED_LANES;");
        }
        GenLoopBody(bind, x->body, Dst {}, head, nullptr, 0, { x->vdef, x->idxdef });
        if (blocked) {
            if (!cond.empty()) {
                L("#if ", cond);
                L("if (gs_short) {");
                ind++;
                spmdtake("gs_cnt");
                ind--;
                L("}");
                L("#endif");
            }
            L("gs_i0 += gs_cnt;");
            ind--;
            L("}");
        }
    };
    // What a block's vectors left, fewer iterations than one has: the rest
    // of a row, from its lane gs_k0 on.
    auto rest = [&](const string &ctr, const string &lov, const string &cond) {
        L("#if ", cond);
        L("int64_t gs_k0 = (int64_t)((uint64_t)", ctr, " - (uint64_t)", lov, ");");
        L("gs_i0 += gs_short ? gs_k0 : gs_k0 / GS_RED_LANES * GS_RED_LANES;");
        L("gs_k0 = gs_short ? 0 : gs_k0 % GS_RED_LANES;");
        // The vectors set every lane of a longer range's.
        L("if (gs_short) {");
        for (size_t r = 0; r < x->reductions.size(); r++)
            if (isflt(r))
                L("    for (gs_j = 0; gs_j < GS_RED_LANES; gs_j++) gs_lane", r, "[gs_j] = ",
                  ReduceIdentity(x->reductions[r].second, x->reductions[r].first->type), ";");
        L("}");
        L("#endif");
        auto pad = string((size_t)(ind + 1) * 4, ' ');
        scalar(cat("#if ", cond, "\n", pad, "GS_SPMD_REST\n", pad,
                   "for (int64_t gs_k = gs_k0; gs_k < gs_cnt; gs_k++) {\n", pad, "#else\n", pad, "GS_SIMD_LOOP\n",
                   pad, header, "\n", pad, "#endif"), cond);
    };
    if (x->par & PF_SIMD) {
        if (range) {
            auto r = Is<RangeExpr>(x->iter);
            auto ct = r ? r->exprtype : x->iter->exprtype;
            if (!x->idxdef && ct->intstorage == et->intstorage && !x->vdef->refwrite) {
                auto ict = CT(ct);
                auto lov = T(), hiv = T();
                L(ict, " ", lov, " = (", ict, ")", unbias(blocked ? "gs_s" : "gs_lo"), ";");
                L(ict, " ", hiv, " = (", ict, ")", unbias(blocked ? "gs_e" : "gs_hi"), ";");
                lowered = SpmdLoop(x, ct, iv, lov, hiv, false, [&](const string &head, const string &cond) {
                    if (blocked) rest(iv, lov, cond);
                    else GenLoopBody([]() {}, x->body, Dst {}, head, nullptr, 0, { x->vdef, x->idxdef });
                });
            } else {
                SpmdNote(x, cat("not lowered: a binder of a type of its own, or an index binder "
                                "(line ", x->line.line, ")"));
            }
        } else if (elem->kind != TY_REF &&
                   !(x->idxdef && (x->idxdef->type->intstorage != IS_I64 || x->idxdef->refwrite))) {
            ArrView v;
            v.elems = "gs_seq";
            v.len = blocked ? "gs_e" : "gs_hi";
            v.elem = elem;
            v.typedelems = typedelems;
            auto ctr = blocked ? T() : string("gs_i"), lov = string(blocked ? "gs_s" : "gs_lo");
            lowered = SpmdLoop(x, ast.inttypes[IS_I64], ctr, lov, v.len, false,
                               [&](const string &head, const string &cond) {
                if (blocked) rest(ctr, lov, cond);
                else scalar(head);
            }, &v);
        } else {
            SpmdNote(x, cat("not lowered: elements that are references, or an index binder of a "
                            "type of its own (line ", x->line.line, ")"));
        }
    }
    if (!lowered.empty()) {
        spmdlowered = true;
        fnsimd = SL_LANES;
    } else {
        if (x->par & PF_SIMD) {
            fnsimd = std::max(fnsimd, SL_CC);
            header = cat("GS_SIMD_LOOP\n", string((size_t)ind * 4, ' '), header);
        }
        scalar(header);
    }
    if (blocked) {
        if (!lowered.empty()) {
            L("#if ", lowered);
            L("if (gs_short) break;");
            L("#endif");
        }
        // The lanes fold in lane order.
        perlane([&](size_t r) {
            auto [vd, op] = x->reductions[r];
            auto blk = cat("gs_blk", r, "[gs_b]"), ct = CT(vd->type);
            return cat(blk, " = (", ct, ")(",
                       ReduceFold(op, vd->type, blk, cat("gs_lane", r, "[gs_j]"), x->line), ")");
        });
        ind--;
        L("}");
    }
    if (blocked && !lowered.empty()) {
        // Beside the vectors: of a range short enough for a lane an
        // iteration, all the blocks in one pass, their iterations being
        // consecutive; and the integers' lanes, one set for all the blocks.
        string shorts, ints;
        auto line = [](string &to, int depth, const auto &...a) {
            to += string((size_t)depth * 4, ' ');
            Append(to, a..., "\n");
        };
        Append(shorts, "#if ", lowered, "\n");
        line(shorts, ind + 1, "int gs_short = gs_n <= GS_RED_BLOCKS * GS_RED_LANES;");
        line(shorts, ind + 1, "int64_t gs_left = gs_e - gs_s;");
        line(shorts, ind + 1, "if (gs_short) gs_e = (int64_t)(gs_base + gs_hi * gs_q + (gs_hi < gs_r ? gs_hi : gs_r));");
        Append(ints, "#if ", lowered, "\n");
        auto anyints = false;
        for (size_t r = 0; r < x->reductions.size(); r++) {
            auto [vd, op] = x->reductions[r];
            auto ct = CT(vd->type), id = ReduceIdentity(op, vd->type);
            if (isflt(r)) {
                line(shorts, ind + 1, ct, " gs_cur", r, " = ", id, ";");
                continue;
            }
            anyints = true;
            line(ints, ind, ct, " gs_ints", r, "[GS_RED_LANES];");
            line(ints, ind, "for (int gs_j = 0; gs_j < GS_RED_LANES; gs_j++) gs_ints", r, "[gs_j] = ", id, ";");
        }
        Append(shorts, "#endif\n");
        Append(ints, "#endif\n");
        body.insert(endinit, "#endif\n");
        body.insert(atinit, cat("#if ", lowered, "\n", string((size_t)(ind + 1) * 4, ' '),
                                "gs_used = GS_RED_LANES;\n#else\n"));
        body.insert(atblock, shorts);
        if (anyints) {
            body.insert(atloop, ints);
            L("#if ", lowered);
            for (size_t r = 0; r < x->reductions.size(); r++) {
                if (isflt(r)) continue;
                auto [vd, op] = x->reductions[r];
                auto loc = VarLoc(vd).s;
                auto ct = CT(vd->type);
                L("for (int gs_j = 0; gs_j < GS_RED_LANES; gs_j++) ", loc, " = (", ct, ")(",
                  ReduceFold(op, vd->type, loc, cat("gs_ints", r, "[gs_j]"), x->line), ");");
            }
            L("#endif");
        }
    }
    accs.reset();
    if (!termjump) Epilogue("");
    cscopes.clear();
    if (stkmax > 0)
        Fail(x->line, cat("internal: the body of this ", TypeCheck::ParName(x), " uses a data stack"));
    stackown[sp] = 0;
    auto plan = PlanTopCaches();
    auto bodyout = ExpandTopMarkers(body, plan);
    assert(bodyout.find("@@gs") == string::npos);
    auto decls = HoistAggregateDecls(bodyout);
    string fnbody = paramcopies + decls;
    for (auto &p : poolbases)
        Append(fnbody, "    uint8_t *", p.second, " = ", gnames[p.first], ".base;\n");
    fnbody += bodyout;
    LineDir(code, x->line);
    if (fnsimd)
        EmitSimdVersions(false, fnsimd == SL_LANES, FnLinkage(), "void", curinfo->cname, params, fnbody,
                         nullptr);
    else Append(code, FnLinkage(), "void ", curinfo->cname, "(", params, ") {\n", fnbody, "}\n\n");
    // As after any function: the body's statements were written under their
    // Goose lines, and what follows (a thunk, gs_init_globals) is not.
    if (linedirs) Append(code, LINE_RESET, "\n");
    curspec = nullptr;
    curinfo = nullptr;
    markers = false;
}

}  // namespace goose
