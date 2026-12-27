// Goose compiler — the typechecker's coroutines (definitions of TypeCheck
// members, typecheck.h; docs/design/coroutines.md).
//
// A `coro fn` declares a frame type and a resume function (Parser::
// DeclareFrame). The frame is a struct of the parameters followed by one
// hidden field, the coroutine's state: a struct each frame instance has for
// itself (CoroInst), holding the tag that says where the body is suspended,
// the results, and a slot for every local that lives across a yield. The
// resume function takes the frame by reference, and the resume value where
// the coroutine declares one, and is checked as any function is: its body is
// the coroutine's, behind declarations that read the parameters out of the
// frame (CoroPrologue). So a resume is a call (CheckResume), the frame is a
// holder like any struct of those fields, and what the body does to storage
// its frame names reaches the resumer as a callee's effects do.
//
// What a frame holds follows from its body, so the state's fields are known
// once the body has been checked: the layout check (SettleFrame), a
// standalone check of the resume function made when something first needs
// to know. It meets the yields in order and gives each local live across one
// a slot. Every later check of the body, one per kind of frame argument a
// resume passes, finds the same locals in the same order.
//
// A yield stores the locals live after it into their slots, returns to the
// resumer, and loads them back as the next resume continues: between two
// yields the locals are the resume function's own, which is what makes a
// frame a plain value (4.9). The stores are assignments the checker makes
// and checks (Yield::kept), which is how R4 is the store rule.
#pragma once

namespace goose {

// ------------------------------------------------------------------
// The frame type.

// The state of a new frame instance: a struct of its own, whose fields
// follow from the body (SettleFrame). `bindings` are the instance's type
// arguments by name.
inline void TypeCheck::BeginFrameInst(StructInst *inst, Line at,
                                      vector<pair<string_view, TypeExpr *>> &bindings) {
    auto st = inst->st;
    auto ci = new CoroInst();
    ast.coroinsts.push_back(ci);
    ci->needed = at;
    ci->sf = st->coro;
    ci->frame = inst;
    ci->frametype = ast.StructOf(st, inst->args, st->line);
    ci->frametype->struc->inst = inst;
    ci->bindings = bindings;
    auto ss = new SStruct();
    ast.corostates.push_back(ss);
    ss->name = ast.Intern(cat(st->name, "#state"));
    ss->ns = st->ns;
    ss->qname = ast.QualifiedName(ss->ns, ss->name);
    ss->line = st->line;
    ss->end = st->end;
    ss->stateof = ci;
    ci->state = ss;
    ci->statetype = ast.StructOf(ss, {}, st->line);
    auto si = ast.NewStructInst();
    si->st = ss;
    si->run = { &ss->fields, &si->ftypes };
    ss->insts.push_back(si);
    ci->statetype->struc->inst = si;
    ci->stateinst = si;
    AddStateField(ci, "tag#", ast.inttypes[IS_U8]);
    inst->coro = ci;
    inst->hasframe = true;
    inst->ftypes.back() = ci->statetype;
    pendingframes.push_back(ci);
}

inline int TypeCheck::AddStateField(CoroInst *ci, string_view name, TypeExpr *t) {
    Field f;
    f.name = name;
    f.line = ci->sf->line;
    f.type = t;
    ci->state->fields.push_back(f);
    ci->stateinst->ftypes.push_back(t);
    return (int)ci->state->fields.size() - 1;
}

// Whether a value of type t holds a coroutine's frame by value.
inline bool TypeCheck::HoldsFrame(TypeExpr *t) {
    switch (t->kind) {
        case TY_STRUCT: return GetStructInst(t)->hasframe;
        case TY_ENUM: return GetEnumInst(t)->hasframe;
        case TY_ARRAY: return HoldsFrame(t->arr->sub);
        case TY_VARIANT: return AnyField(t, [&](TypeExpr *ft) { return HoldsFrame(ft); });
        default: return false;
    }
}

// Whether a struct holding frames is flat: where its own fields are, and
// each frame's state is, which its layout check says.
inline bool TypeCheck::FlatWithFrames(StructInst *si) {
    if (!si->flat) return false;
    if (si->coro) {
        SettleFrame(si->coro, si->st->line);
        if (si->coro->layout == CoroInst::SETTLING) return false;
        return si->coro->stateinst->flat;
    }
    for (auto ft : si->ftypes)
        if (ft && HoldsFrame(ft) && !IsFlat(ft)) return false;
    return true;
}

// The types a coroutine's header names, as this instance has them: fixed-
// size values, as its parameters are, since a frame is one (4.1).
inline void TypeCheck::CoroSignature(CoroInst *ci) {
    if (ci->sigknown) return;
    auto sf = ci->sf;
    WithBindings(ci->bindings, [&] {
        auto fixed = [&](TypeExpr *te, const char *what, int pos) {
            if (IsRelRef(te))
                Error(sf->line, cat("coro fn ", sf->name, "'s ", what, " cannot be the relative "
                                    "reference ", TypeStr(te), ": it is a value, which is never "
                                    "relative (§3.9)"));
            auto t = Subst(te);
            ValidateType(t, sf->line, pos);
            if (ClassOf(t) != SC_FIXED)
                Error(sf->line, cat("coro fn ", sf->name, "'s ", what, " is ", TypeStr(t),
                                    ", which is not fixed-size: a coroutine hands over and keeps "
                                    "fixed-size values only, and appends what grows to a buffer "
                                    "it is given (coroutines.md 4.1)"));
            if (HoldsLinear(t))
                Error(sf->line, cat("coro fn ", sf->name, "'s ", what, " ", TypeStr(t),
                                    " holds a linear value, which a coroutine does not pass"));
            if (HasRelRefT(t))
                Error(sf->line, cat("coro fn ", sf->name, "'s ", what, " ", TypeStr(t),
                                    " holds self-relative references, which a copy does not "
                                    "keep (§3.9)"));
            return t;
        };
        if (sf->yieldtype) ci->yieldtype = fixed(sf->yieldtype, "yield type", VT_RET);
        if (sf->resumetype) ci->resumetype = fixed(sf->resumetype, "resume type", VT_PARAM);
        for (auto rt : sf->rets) ci->results.push_back(fixed(rt, "result", VT_RET));
    });
    ci->sigknown = true;
}

// The layout check: what the frame's state holds, from a standalone check of
// the resume function with this instance's types, made where something first
// asks (`at`). A body the check finds an error in leaves the frame failed,
// and every later use of it a consequence of that error.
// The state a frame's layout check runs in, and leaves as it found it: that
// of a root (Checkpoint lists what one is), with each global that has a
// type initialized, since the check is of what the body may do in any
// resume, whenever the program runs one. A global whose initializer is not
// checked yet has the type its declaration gives it, where it gives one.
struct TypeCheck::LayoutRoot {
    TypeCheck &tc;
    struct GlobalFlow { VarDef *v; TypeExpr *type; bool assigned, maybeassigned; TypeExpr *narrowed; };
    vector<GlobalFlow> globals;
    Saved<vector<Frame>> frames;
    Saved<vector<Scope>> scopes;
    Saved<vector<VarDef *>> vars;
    Saved<vector<pair<int, SFunction *>>> localfns;
    Saved<vector<BlockPos>> blockpos;
    Saved<vector<BodyState *>> outerbodies;
    Saved<vector<CycleRound>> cyclerounds;
    Saved<BodyState> cur;
    Saved<int> deferbodies;
    Saved<bool> reachable;
    Saved<Node *> fitnode;
    Saved<vector<Val>> lastcallrets;
    LayoutRoot(TypeCheck &t)
        : tc(t), frames(t.frames, { Frame {} }), scopes(t.scopes, {}), vars(t.vars, {}),
          localfns(t.localfns, {}), blockpos(t.blockpos, {}), outerbodies(t.outerbodies, {}),
          cyclerounds(t.cyclerounds, {}), cur(t.cur, {}), deferbodies(t.deferbodies, 0),
          reachable(t.reachable, true), fitnode(t.fitnode, nullptr),
          lastcallrets(t.lastcallrets, {}) {
        tc.layoutdepth++;
        for (auto g : tc.ast.globals)
            for (auto v : g->defs) {
                globals.push_back({ v, v->type, v->assigned, v->maybeassigned, v->narrowed });
                v->narrowed = nullptr;
                if (v->assigned || tc.failedglobals.count(v)) continue;
                if (!v->type && g->type && g->defs.size() == 1) {
                    v->type = tc.DeclType(g->type, tc.Subst(g->type));
                    if (g->isconst) v->type = tc.ast.ConstOf(v->type);
                }
                if (v->type) v->assigned = v->maybeassigned = true;
            }
    }
    ~LayoutRoot() {
        for (auto &g : globals) {
            g.v->type = g.type;
            g.v->assigned = g.assigned;
            g.v->maybeassigned = g.maybeassigned;
            g.v->narrowed = g.narrowed;
        }
        tc.layoutdepth--;
    }
};

inline void TypeCheck::SettleFrame(CoroInst *ci, Line at) {
    if (ci->layout == CoroInst::SETTLED || ci->layout == CoroInst::SETTLING) return;
    if (ci->layout == CoroInst::FAILED) throw Abandoned {};
    ci->layout = CoroInst::SETTLING;
    if (at.line) ci->needed = at;
    erase(pendingframes, ci);
    struct Fail {
        CoroInst *ci;
        ~Fail() { if (ci->layout == CoroInst::SETTLING) ci->layout = CoroInst::FAILED; }
    } fail { ci };
    {
        // Whatever asked may be building a type or substituting with an
        // instantiation's bindings: the check is a root of its own.
        Saved<int> tb(typesbuilding, 0);
        Saved<vector<TypeExpr *>> tc(typechain, {});
        Saved<vector<LaterPointee>> lp(laterpointees, {});
        Saved<vector<pair<string_view, TypeExpr *>> *> eb(extrabindings, nullptr);
        Saved<bool> bo(bindonly, false);
        Saved<const vector<GenericParam> *> oe(ownexclude, nullptr);
        LayoutRoot root(*this);
        CoroSignature(ci);
        for (size_t i = 0; i < ci->results.size(); i++)
            AddStateField(ci, ast.Intern(cat("result#", i)), ci->results[i]);
        ci->firstslot = (int)ci->state->fields.size();
        auto rf = ci->sf->resumefn;
        auto spec = ast.NewFnSpec();
        spec->sf = rf;
        spec->bindings = ci->bindings;
        spec->layoutcheck = true;
        spec->argtypes.push_back(ast.RefTo(ci->frametype, rf->line));
        if (ci->resumetype) spec->argtypes.push_back(ci->resumetype);
        CheckStandalone(spec, ci->needed);
    }
    // Each yield has its own tag starting at CORO_TAG_YIELD.
    auto si = ci->stateinst;
    if (ci->yields + CORO_TAG_YIELD > 255) {
        ci->state->fields[0].type = si->ftypes[0] = ast.inttypes[IS_U16];
        if (ci->yields + CORO_TAG_YIELD > 65535)
            Error(ci->sf->line, cat("coro fn ", ci->sf->name, " has more yields than its frame's "
                                    "tag counts"));
    }
    si->flat = true;
    for (auto ft : si->ftypes) si->flat = si->flat && IsFlat(ft);
    si->hasframe = false;
    for (auto ft : si->ftypes) si->hasframe = si->hasframe || HoldsFrame(ft);
    si->validated = true;
    ci->layout = CoroInst::SETTLED;
}

// The frames instantiated and not laid out yet, each as a root of its own:
// done where a check can begin (a statement's start, once the globals are
// initialized, whose order a body's check would otherwise depend on), so
// that no query about a type has to do it on the way.
inline void TypeCheck::SettlePending() {
    while (!pendingframes.empty()) {
        auto ci = pendingframes.back();
        pendingframes.pop_back();
        if (ci->layout == CoroInst::PENDING) SettleFrame(ci, Line {});
    }
}

// Once every root is checked: the frames nothing asked about, and whether
// each type holding one is flat, which the later passes read as they do
// any struct's.
inline void TypeCheck::FinishFrames() {
    for (size_t i = 0; i < ast.coroinsts.size(); i++) {
        auto ci = ast.coroinsts[i];
        if (ci->layout == CoroInst::PENDING) CheckRoot([&] { SettleFrame(ci, Line {}); });
    }
    pendingframes.clear();
    for (size_t i = 0; i < ast.structinsts.size(); i++) {
        auto si = ast.structinsts[i];
        if (!si->hasframe || si->failed) continue;
        CheckRoot([&] { si->flat = FlatWithFrames(si); }, false);
    }
    for (size_t i = 0; i < ast.enuminsts.size(); i++) {
        auto ei = ast.enuminsts[i];
        if (!ei->hasframe || ei->failed) continue;
        CheckRoot([&] {
            for (auto &run : ei->runs)
                for (auto ft : *run.ftypes)
                    if (ft && HoldsFrame(ft)) ei->flat = ei->flat && IsFlat(ft);
        }, false);
    }
}

// ------------------------------------------------------------------
// The resume function's body.

// The frame instance a coroutine's body is being checked for, by the frame
// checking it; null in any other body. A block's body is no part of one
// (CheckYield).
inline CoroInst *TypeCheck::CurCoro() {
    auto &fr = frames.back();
    return fr.spec && fr.sf && fr.sf->coro && !fr.isfunval && !fr.isdefault ? fr.spec->coro
                                                                            : nullptr;
}

// Before a resume function's body is checked (CheckSpecBodyOnce): the frame
// it runs, and what it returns to a resume, the yielded value and whether
// the coroutine yielded. A layout check of a coroutine that declares no
// yield type learns it from the first yield.
inline void TypeCheck::BeginCoroSpec(FnSpec *spec, Line callline) {
    auto ft = spec->argtypes[0]->ref->sub;
    auto ci = GetStructInst(ft)->coro;
    spec->coro = ci;
    if (!spec->layoutcheck) {
        SettleFrame(ci, callline);
        if (ci->layout != CoroInst::SETTLED)
            Error(callline, cat("coro fn ", ci->sf->name, " is resumed while its own frame is "
                                "being laid out: a coroutine cannot run itself (coroutines.md 4.4)"));
    }
    CoroSignature(ci);
    spec->coroslots = 0;
    if (spec->retsknown) return;
    if (ci->yieldtype) spec->rets = { ci->yieldtype, ast.booltype };
    else if (!spec->layoutcheck) spec->rets = { ast.booltype };
    else return;
    spec->retsknown = true;
}

// A coroutine's body as its resume function has it: each parameter a
// variable read out of the frame as a resume begins, a `var` one a `var`,
// then the body, then the return that finishes the frame where the body's
// text ends. A value the body ends in is its result, as a return of it.
inline void TypeCheck::CoroPrologue(FnSpec *spec) {
    auto sf = spec->sf->coro;
    auto body = spec->body;
    auto line = sf->line;
    vector<Node *> stmts;
    for (size_t i = 0; i < sf->params.size(); i++) {
        auto &p = sf->params[i];
        auto vd = ast.New<VarDecl>(p.line.line ? p.line : line, p.isvar);
        vd->names.push_back(p.name);
        vd->type = p.type;
        vd->coroparam = (int)i;
        vd->inits.push_back(ast.New<Dot>(line, ast.New<Ident>(line, "frame#"), p.name));
        stmts.push_back(vd);
    }
    body->stmts.insert(body->stmts.begin(), stmts.begin(), stmts.end());
    if (body->brokenat >= 0) body->brokenat += (int)stmts.size();
    if (auto tail = body->tail) {
        if (!sf->rets.empty() && !IsValuelessTail(tail)) {
            auto r = ast.New<Return>(tail->line);
            r->end = tail->end;
            r->vals.push_back(tail);
            body->stmts.push_back(r);
        } else {
            body->stmts.push_back(tail);
        }
        body->tail = nullptr;
    }
    auto end = ast.New<Return>(Line { sf->end.line, sf->end.fileidx, 0 });
    end->implicit = true;
    body->stmts.push_back(end);
}



// `frame#.coro#.<field>`: a field of the state of the frame being run.
inline Node *TypeCheck::StateField(Line line, VarDef *frame, string_view field) {
    auto id = ast.New<Ident>(line, "frame#");
    id->bound = frame;
    return ast.New<Dot>(line, ast.New<Dot>(line, id, "coro#"), field);
}

// The type of the slot a local of type t is kept in: its own, without the
// constness an inferred type takes from where its value came (§9.5), which
// one check of the body may give it and another not. A slot of a reference
// or slice holds a read-only one as well.
inline TypeExpr *TypeCheck::SlotType(TypeExpr *t) {
    return IsRefOrSlice(t) ? ast.ConstOf(t) : ast.PlainOf(t);
}

// The slot of local v, which lives across a yield: the next one the layout
// check gives, or, in a later check, the one it gave the local met at this
// point, which has this type.
inline int TypeCheck::CoroSlot(FnSpec *spec, VarDef *v, Node *at) {
    if (v->coroslot >= 0) return v->coroslot;
    auto ci = spec->coro;
    auto st = SlotType(v->type);
    auto k = ci->firstslot + spec->coroslots++;
    if (spec->layoutcheck) {
        string name(v->name);
        for (auto n = 2;; n++) {
            auto taken = false;
            for (auto &f : ci->state->fields) taken = taken || f.name == name;
            if (!taken) break;
            name = cat(v->name, "#", n);
        }
        auto idx = AddStateField(ci, ast.Intern(name), st);
        assert(idx == k);
        (void)idx;
    } else if (k >= (int)ci->stateinst->ftypes.size() || !TypeEq(ci->stateinst->ftypes[k], st)) {
        Error(at, cat("internal: the frame of coro fn ", ci->sf->name, " was laid out without a "
                      "slot for ", v->name, " (", TypeStr(st), ") here"));
    }
    return v->coroslot = k;
}

// What a suspension at node `at` asks of the code around it, in the frame
// checking the body (R1, R2, R5, R8), and of the locals in scope: each one
// named again after this point (R3, UsedAfter) is kept in its slot of the
// frame, stored before the suspension and loaded after it.
inline void TypeCheck::CheckSuspension(Yield *y) {
    auto fi = (int)frames.size() - 1;
    auto &fr = frames[fi];
    auto spec = fr.spec;
    auto ci = spec->coro;
    auto name = ci->sf->name;
    auto what = y->forcall ? cat("calls coro fn ", y->forcall->name, ", which yields,")
                           : string("yields");
    // R5: a defer written before here runs when its block ends, in whatever
    // resume that is, or never, for a frame nobody resumes again.
    for (auto i = fr.scopebase; i < (int)scopes.size(); i++)
        if (scopes[i].hasdefer)
            Error(y, cat("coro fn ", name, " ", what, " while a defer is pending (declared at ",
                         Where(scopes[i].deferline), "): the block it guards would end in a "
                         "later resume, or never (coroutines.md R5); end the block before the "
                         "yield"));
    // R1: a suspended frame keeps no data stack, and discharges no
    // obligation (docs/design/ownership.md 5.2).
    for (auto vi = fr.varbase; vi < (int)vars.size(); vi++) {
        auto v = vars[vi];
        if (!v->type) continue;
        if (NeedsCycleStack(v->type))
            Error(y, cat("coro fn ", name, " ", what, " while non-fixed-size local ", v->name,
                         " (declared at ", Where(v->line), ") is in scope: a suspended coroutine "
                         "keeps no data stack (coroutines.md R1); end its scope before the "
                         "yield, or keep the data outside the coroutine and pass it in"));
        if (v->linear && v->lin.state != LS_CONSUMED && v->lin.state != LS_EMPTY)
            Error(y, cat("coro fn ", name, " ", what, " while ", v->name, " (declared at ",
                         Where(v->line), ") holds a linear value: a suspended coroutine may be "
                         "dropped or copied, so it cannot hold an obligation (coroutines.md R1); "
                         "consume it before the yield, or keep it in storage outside the "
                         "coroutine"));
    }
    // R2 and R8: what the statement evaluated before this point and has
    // not used yet would have to be kept across the suspension.
    auto &path = cur.nodepath;
    // A compound assignment reads its target before the right operand,
    // which can itself write the target on either side of the suspension.
    vector<VarDef *> olds;
    for (size_t k = 0; k + 1 < path.size(); k++) {
        auto &e = path[k];
        if (e.frame != fi) continue;
        auto n = e.node;
        auto next = path[k + 1].node;
        if (auto fl = Is<ForLoop>(n)) {
            auto r = Is<RangeExpr>(fl->iter);
            if (next == fl->iter || (r && (next == r->lo || next == r->hi)))
                Error(y, "a for loop's sequence or bounds cannot yield: bind the value to a "
                         "`let` before the loop");
            CoroForLoop(fl, y);
            continue;
        }
        // R2: a temporary a construct's head left, or an earlier operand.
        Node *t = nullptr;
        if (auto ie = Is<IfExpr>(n)) {
            if (next != ie->cond) t = FindTemp(ie->cond);
        } else if (auto m = Is<MatchExpr>(n)) {
            if (next != m->scrutinee) t = FindTemp(m->scrutinee);
        } else if (auto w = Is<While>(n)) {
            if (next != w->cond) t = FindTemp(w->cond);
        }
        auto i = 0;
        ForOperands(n, [&](Node *ch, HoldKind) {
            if (!t && i++ < e.pos) t = FindTemp(ch);
        });
        if (t)
            Error(y, cat("coro fn ", name, " ", what, " while the non-fixed-size temporary ",
                         ExprStr(t), " (evaluated at ", Where(t->line), ") is live: a temporary "
                         "lives to the end of its statement, on a data stack a suspended "
                         "coroutine does not keep (coroutines.md R2); build it in a statement "
                         "before this one"));
        if (path[k + 1].idx < 0) continue;
        // `next` is an operand of n: n uses its value after the suspension,
        // which a variable can wait for, and nothing else can.
        auto idx = path[k + 1].idx;
        auto ok = false;
        if (auto vd = Is<VarDecl>(n)) ok = vd->inits.size() == 1;
        else if (auto a = Is<Assign>(n)) {
            auto id = Is<Ident>(a->lval);
            ok = idx == 1 && id && id->vdef && !id->vdef->isglobal && id->vdef->type &&
                 id->vdef->type->kind != TY_REF;
            if (ok && a->op != T_ASSIGN) {
                ok = id->vdef->coroparam < 0;
                if (ok && !a->coroold) {
                    auto v = a->coroold = ast.NewVarDef();
                    v->name = "assign#old";
                    v->line = a->line;
                    v->type = id->vdef->type;
                    v->ownerspec = spec;
                    v->depth = id->vdef->depth;
                    v->assigned = v->maybeassigned = true;
                }
                if (ok) olds.push_back(a->coroold);
            }
            // A return's value on its way into the frame (CheckCoroReturn):
            // the slot is a path from the frame every resume is given.
            auto base = a->lval;
            while (auto d = Is<Dot>(base)) base = d->obj;
            if (auto b = Is<Ident>(base); b && b->bound == spec->params[0]) ok = idx == 1;
        } else if (auto r = Is<Return>(n)) ok = r->vals.size() == 1;
        else if (auto b = Is<Binary>(n)) ok = idx == 0 || b->op == T_ANDAND || b->op == T_OROR;
        else if (Is<Unary>(n) && Is<Unary>(n)->op != T_BITAND) ok = true;
        else if (Is<AsCast>(n) || Is<Break>(n)) ok = true;
        else if (auto d = Is<Dot>(n)) ok = !d->variantconst;
        if (ok) continue;
        const char *where = Is<Call>(n) ? "an argument of a call"
                            : Is<StructLit>(n) || Is<ArrayLit>(n) ? "a literal"
                            : Is<Index>(n) || Is<SliceExpr>(n) ? "an index or slice"
                            : Is<Binary>(n) ? "the right operand of an operator"
                            : Is<Assign>(n) ? "an assignment to storage, or a compound one to "
                                              "a parameter"
                            : "an expression";
        Error(y, cat(y->forcall ? cat("this call of coro fn ", y->forcall->name, ", which yields,")
                                : string("this yield"),
                     " stands in ", where, ", whose evaluation it would interrupt: what a "
                     "statement has evaluated is not kept across a suspension, only variables "
                     "are (coroutines.md R8); take its value with a `let` in a statement of its "
                     "own first"));
    }
    // R3: the locals named again after this point.
    vector<Yield::Kept> kept;
    auto frame = spec->params[0];
    auto keep = [&](VarDef *v, bool isparam) {
        for (auto &k : y->kept)
            if (k.var == v) { kept.push_back(k); return; }
        Yield::Kept k;
        k.var = v;
        auto id = ast.New<Ident>(y->line, v->name);
        id->bound = v;
        auto slot = isparam ? (Node *)ast.New<Dot>(y->line, FrameIdent(y->line, frame), v->name)
                            : StateField(y->line, frame, SlotName(spec, v));
        auto byref = v->type->kind == TY_REF;
        k.store = ast.New<Assign>(y->line, byref ? T_DOTASSIGN : T_ASSIGN, slot, id);
        if (!isparam) k.load = StateField(y->line, frame, SlotName(spec, v));
        kept.push_back(k);
    };
    for (auto vi = fr.varbase; vi < (int)vars.size(); vi++) {
        auto v = vars[vi];
        if (v->isparam || !v->type || v->componentowner) continue;
        if (v->coroparam >= 0) {
            // A `var` parameter is the frame's field, which the owner of the
            // frame reads and writes between resumes.
            if (v->isvar) keep(v, true);
            continue;
        }
        // One filled in place keeps what was written of it.
        if (!v->assigned && !(v->isvar && FilledInPlace(v->type))) continue;
        if (!UsedAfter(v)) continue;
        if (ZeroSizeKind(v->type)) continue;
        auto t = v->type;
        // A frame keeps no linear value, and so no slot that could hold
        // one: with one, every frame of the coroutine would hold an
        // obligation.
        if (HoldsLinear(t))
            Error(y, cat(v->name, " (declared at ", Where(v->line), ") is named again after "
                         "this yield, and a variable of type ", TypeStr(t), " is not kept across "
                         "one, whether or not it holds a value now: a suspended coroutine may be "
                         "dropped or copied (coroutines.md R1); declare it in a block that ends "
                         "before the yield, or anew after it"));
        if (IsRelRef(t) || HasRelRefT(t))
            Error(y, cat(v->name, " (declared at ", Where(v->line), ") lives across this yield "
                         "and ", IsRelRef(t) ? "is" : "holds", " a self-relative reference, "
                         "which a frame cannot keep: a frame is copied as a value (coroutines.md "
                         "4.9); keep the plain reference"));
        if (IsRefOrSlice(t) && v->ref.reusable)
            Error(y, cat(v->name, " (declared at ", Where(v->line), ") lives across this yield "
                         "and refers to a reusable pool with its freelist, which a frame's "
                         "field does not carry: name the pool where it is used"));
        // R4: what a frame keeps may not point into the activation.
        auto holder = !IsRefOrSlice(t) && HoldsPlainRef(t);
        if (IsRefOrSlice(t) || holder) {
            const Roots &roots = holder ? v->contents : v->ref.AsRoots();
            for (auto &a : roots.alts) {
                auto r = a.root;
                if (!r || r->isglobal) continue;
                if (IsTemp(r))
                    Error(y, cat(v->name, " (declared at ", Where(v->line), ") lives across "
                                 "this yield and refers to a temporary (coroutines.md R4)"));
                if (r->ownerspec == spec)
                    Error(y, cat(v->name, " (declared at ", Where(v->line), ") lives across "
                                 "this yield and refers to ", r->name, ", a ",
                                 r->coroparam >= 0 ? "parameter" : "local", " of the coroutine: "
                                 "the coroutine's own variables are loaded afresh by each resume, "
                                 "so no reference to one outlasts a yield (coroutines.md R4); "
                                 "keep an index, or keep the data outside the coroutine and pass "
                                 "it in by reference"));
            }
        }
        CoroSlot(spec, v, y);
        keep(v, false);
    }
    for (auto v : olds) {
        CoroSlot(spec, v, y);
        keep(v, false);
    }
    y->kept = std::move(kept);
    for (auto &k : y->kept) {
        Saved<Ident *> filled(cur.filledroot, Is<Ident>(Is<Assign>(k.store)->rhs));
        CheckStmt(k.store);
        if (!k.load) continue;
        // The slot read back, as the variable's type: a reference stays one.
        DestScope ds(*this, Dest {});
        SlotScope ss(*this, false);
        CheckValue(k.load, SlotType(k.var->type));
    }
    // A parameter is read out of the frame again by the next resume, and a
    // frame's fields are its owner's to replace meanwhile; so is whatever a
    // global optional refers to.
    for (auto vi = fr.varbase; vi < (int)vars.size(); vi++)
        if (vars[vi]->coroparam >= 0) vars[vi]->narrowed = nullptr;
    for (auto g : narrowedglobals) g->narrowed = nullptr;
    cur.kills.clear();
    // Nor is a linear field in storage that the body emptied known to be
    // empty still: whoever runs meanwhile may have filled it.
    ClearLinearEmpties(y);
}

inline Node *TypeCheck::FrameIdent(Line line, VarDef *frame) {
    auto id = ast.New<Ident>(line, "frame#");
    id->bound = frame;
    return id;
}

inline string_view TypeCheck::SlotName(FnSpec *spec, VarDef *v) {
    return spec->coro->state->fields[(size_t)v->coroslot].name;
}

// A `for` whose body yields (R8): the loop's own state is kept in variables
// of the loop (CheckFor), so a sequence is walked by index where it lies,
// and has to be one the loop can find again after a resume.
inline void TypeCheck::CoroForLoop(ForLoop *fl, Yield *y) {
    fl->suspends = true;
    if (fl->iterkind != IK_ARRAY && fl->iterkind != IK_SLICE) return;
    auto n = fl->iter;
    if (auto u = Is<Unary>(n); u && u->op == T_BITAND) n = u->child;
    auto path = n;
    while (auto d = Is<Dot>(path)) {
        if (!d->IsField()) break;
        path = d->obj;
    }
    auto id = Is<Ident>(path);
    if (!id || !id->vdef)
        Error(y, cat("this yield is in a for loop over ", ExprStr(fl->iter), ", which the loop "
                     "evaluated once and would have to keep across the suspension (coroutines.md "
                     "R8): bind the sequence to a `let` before the loop, which then walks it "
                     "where it lies"));
    auto et = fl->vdef ? fl->vdef->type : nullptr;
    auto seq = fl->iter->exprtype;
    if (seq && seq->kind == TY_REF) seq = seq->ref->sub;
    auto elem = seq && seq->kind == TY_ARRAY ? seq->arr->sub
                : seq && seq->kind == TY_SLICE ? seq->sub : et;
    if (elem && ClassOf(elem) != SC_FIXED)
        Error(y, cat("this yield is in a for loop over elements that are not fixed-size (",
                     TypeStr(elem), "), which the loop walks with a cursor it cannot keep "
                     "across a suspension (coroutines.md R8)"));
}

// The variables a `for` in a coroutine's body counts with, declared in the
// loop's scope beside its binders: what a yield in the body keeps of the
// loop (CheckSuspension). `ctr` and `end` are the types of the counter and
// the end, null for none.
inline void TypeCheck::CoroForVars(ForLoop *fl, TypeExpr *ctr, TypeExpr *end) {
    if (!CurCoro()) return;
    auto mk = [&](VarDef *&slot, string_view name, TypeExpr *t) {
        if (!t) return;
        slot = NewVar(name, t, fl->line, true, slot);
        slot->assigned = slot->maybeassigned = true;
    };
    mk(fl->coroctr, "for#i", ctr);
    mk(fl->coroend, "for#end", end);
    if (end && fl->idxdef) mk(fl->coroindex, "for#index", ast.inttypes[IS_I64]);
}

// ------------------------------------------------------------------
// yield.

inline Val TypeCheck::CheckYield(Yield *y) {
    auto &fr = frames.back();
    if (fr.isdefault)
        Error(y, "a default value cannot yield: it has no frame to suspend (coroutines.md R7)");
    if (deferbodies && InDeferBody())
        Error(y, "a defer body cannot yield: it runs as a block is left (coroutines.md R7)");
    if (fr.isfunval)
        Error(y, cat("a block cannot yield in this implementation: the function it is passed to",
                     fr.spec && fr.spec->sf ? cat(", ", fr.spec->sf->name, ",") : string(),
                     " would be suspended with it, and its variables are not the frame's "
                     "(coroutines.md 4.6); write the loop in the coro fn itself"));
    // An iteration of a marked loop runs where and when the pool runs it,
    // on a thread with no frame to suspend (§11.3).
    if (auto pb = CurParBody())
        Error(y, cat("yield cannot leave the body of a ", ParName(pb->loop),
                     ": its iterations are independent of one another and of the coroutine's "
                     "resumes (§11.3)"));
    auto ci = CurCoro();
    if (!ci)
        Error(y, cat("yield outside the body of a coro fn: fn ",
                     fr.sf ? fr.sf->name : string_view("?"), " cannot suspend the coroutine it "
                     "is declared in (coroutines.md R7)"));
    auto spec = fr.spec;
    auto name = ci->sf->name;
    if (spec->incycle)
        Error(y, cat("coro fn ", name, " yields inside a recursive cycle (coroutines.md R7)"));
    y->frame = spec->params[0];
    y->resumed = ci->resumetype ? spec->params[1] : nullptr;
    // The value handed over.
    vector<Val> vals;
    if (y->val) {
        if (spec->retsknown && !ci->yieldtype)
            Error(y, y->forcall
                         ? cat("coro fn ", y->forcall->name, " yields values, and coro fn ", name,
                               ", which calls it, yields none: a called coroutine yields what "
                               "its caller does (coroutines.md 4.4)")
                         : cat("coro fn ", name, " yields no value here: an earlier yield gave "
                               "none, and it declares no yield type"));
        Val v;
        {
            DestScope rd(*this, ResultDest(spec, 0));
            SlotScope ss(*this, false);
            if (!ci->yieldtype) {
                // The layout check's first yield: its type is the coroutine's.
                auto entry = MarkFlow();
                v = CheckValue(y->val, nullptr);
                NoUntypedEmptyArray(v, y->val, "a yield");
                if (v.isnull) Error(y->val, "null needs a declared yield type");
                auto t = ValueType(v.type);
                if (t->kind == TY_VARIANT && t->var->adt->kind == TY_ENUM) t = t->var->adt;
                if (t->kind == TY_VOID) Error(y->val, "this yield's value has no type");
                if (t == fntype) Error(y->val, "a function value cannot be yielded (§7.6)");
                if (ClassOf(t) != SC_FIXED || HoldsLinear(t) || HasRelRefT(t))
                    Error(y->val, cat("coro fn ", name, " cannot yield a ", TypeStr(t),
                                      ": a yield hands over a fixed-size value that holds "
                                      "no linear value (coroutines.md 4.1)"));
                ci->yieldtype = ast.PlainOf(t);
                spec->rets = { ci->yieldtype, ast.booltype };
                spec->retsknown = true;
                RewindFlow(entry);
            }
            v = CheckValue(y->val, ci->yieldtype);
        }
        if (auto t = ValueType(v.type); !TypeEq(ast.PlainOf(t), ci->yieldtype) && y->forcall)
            Error(y, cat("coro fn ", y->forcall->name, " yields ", TypeStr(t), ", and coro fn ",
                         name, ", which calls it, yields ", TypeStr(ci->yieldtype), ": a called "
                         "coroutine yields what its caller does (coroutines.md 4.4)"));
        // What the resumer gets may not point into the activation.
        auto isrs = IsRefOrSlice(ci->yieldtype);
        if (isrs || HoldsPlainRef(ci->yieldtype)) {
            const Roots &roots = isrs ? v.AsRoots() : ContentsOf(v);
            for (auto &a : roots.alts)
                if (a.root && (a.root->ownerspec == spec || IsTemp(a.root)))
                    Error(y, cat("yielding a reference rooted in ", a.root->name, ", which the "
                                 "coroutine's suspension does not keep (coroutines.md R4)"));
        }
        vals.push_back(v);
    } else {
        if (ci->yieldtype)
            Error(y, y->forcall
                         ? cat("coro fn ", y->forcall->name, " yields no value, and coro fn ", name,
                               ", which calls it, yields ", TypeStr(ci->yieldtype), ": a called "
                               "coroutine yields what its caller does (coroutines.md 4.4)")
                         : cat("coro fn ", name, " yields a ", TypeStr(ci->yieldtype),
                               ": this yield needs a value"));
        if (!spec->retsknown) {
            spec->rets = { ast.booltype };
            spec->retsknown = true;
        }
    }
    Val yes;
    yes.type = ast.booltype;
    vals.push_back(yes);
    RecordReturn(spec, vals, y);
    // The answers accepted.
    y->accepts.clear();
    auto rt = ci->resumetype;
    if (y->hasas) {
        if (!rt)
            Error(y, cat("coro fn ", name, " declares no resume type, so its yields have no "
                         "value to narrow with `as`"));
        if (rt->kind != TY_ENUM)
            Error(y, cat("`as` names variants of the resume type, and ", TypeStr(rt),
                         " is not an enum"));
        auto en = rt->enu->en;
        vector<bool> named(en->variants.size(), false);
        for (auto &[vn, vl] : y->as) {
            auto v = en->FindVariant(vn);
            if (!v) Error(vl, cat("enum ", en->name, " has no variant ", vn));
            auto vi = en->VariantIndex(v);
            if (named[vi]) Error(vl, cat("variant ", vn, " is named twice"));
            named[vi] = true;
        }
        for (size_t vi = 0; vi < named.size(); vi++)
            if (named[vi]) y->accepts.push_back(&en->variants[vi]);
    }
    // The union of the lists over the coroutine's yields, a called
    // coroutine's among them (CheckResume).
    if (rt && rt->kind == TY_ENUM) {
        auto n = rt->enu->en->variants.size();
        if (ci->accepted.size() < n) ci->accepted.resize(n, false);
        if (y->forcall) {
            auto sub = y->forcallinst;
            if (!sub || sub->acceptsall || !sub->resumetype) ci->acceptsall = true;
            else
                for (size_t i = 0; i < n && i < sub->accepted.size(); i++)
                    ci->accepted[i] = ci->accepted[i] || sub->accepted[i];
        } else if (!y->hasas) {
            ci->acceptsall = true;
        } else {
            for (auto v : y->accepts) ci->accepted[(size_t)rt->enu->en->VariantIndex(v)] = true;
        }
    }
    if (spec->layoutcheck && coroyields.insert(y).second) ci->yields++;
    CheckSuspension(y);
    // The resume returns here, to a caller that goes on from the state the
    // body is in now: an exit of the function, as a return is.
    NoteExit((int)frames.size() - 1);
    // The yield's value: what the next resume passes.
    if (!rt) return VoidVal();
    auto id = ast.New<Ident>(y->line, "resumed#");
    id->bound = y->resumed;
    auto rv = CheckV(id, nullptr);
    Val v;
    v.type = y->accepts.size() == 1 ? ast.VariantTypeOf(rt, y->accepts[0], y->line) : rt;
    // A copy of the parameter's value, holding what that holds.
    if (IsRefOrSlice(rt)) {
        v.SetProv(rv);
    } else {
        if (HoldsPlainRef(rt)) {
            v.contents = ContentsOf(rv);
            v.holderset = true;
        }
        v.Set(TempRoot(), false);
        v.writable = false;
    }
    return v;
}

// ------------------------------------------------------------------
// return.

// A return finishing the coroutine whose body frame tf checks: its values
// are the coroutine's results, each stored into the frame, where result()
// reads it once the resume that ran this has said the coroutine is done.
inline void TypeCheck::CheckCoroReturn(Return *r, int tf) {
    auto spec = frames[tf].spec;
    auto ci = spec->coro;
    auto name = ci->sf->name;
    if (!r->from.empty())
        Error(r, cat("`return ... from` a coro fn is not supported yet: a coroutine's return "
                     "finishes its frame (coroutines.md 4.7)"));
    if (tf != (int)frames.size() - 1)
        Error(r, cat("a return in a block, which would finish coro fn ", name, " from inside "
                     "the function running the block, is not supported yet (coroutines.md 4.7)"));
    r->target = frames[tf].sf;
    r->targetspec = spec;
    auto frame = spec->params[0];
    if (!r->finishes) {
        if (r->implicit && !ci->results.empty())
            Error(ci->sf->line, cat("coro fn ", name, " can finish without its result: its body "
                                    "can end without a return"));
        if (r->vals.size() != ci->results.size())
            Error(r, cat("returning ", (int64_t)r->vals.size(), " value(s), coro fn ", name,
                         " has ", (int64_t)ci->results.size(), " result(s)"));
        // The values stay in `vals` for what prints the return.
        for (size_t i = 0; i < r->vals.size(); i++) {
            auto slot = StateField(r->line, frame, ci->state->fields[1 + i].name);
            auto byref = ci->results[i]->kind == TY_REF;
            r->stores.push_back(ast.New<Assign>(r->vals[i]->line,
                                                byref ? T_DOTASSIGN : T_ASSIGN, slot, r->vals[i]));
        }
        // The `var` parameters, as a yield stores them: the frame's owner
        // may read them once the coroutine is done.
        for (auto vi = frames[tf].varbase; vi < (int)vars.size(); vi++) {
            auto v = vars[vi];
            if (v->coroparam < 0 || !v->isvar) continue;
            auto id = ast.New<Ident>(r->line, v->name);
            id->bound = v;
            r->stores.push_back(ast.New<Assign>(
                r->line, v->type->kind == TY_REF ? T_DOTASSIGN : T_ASSIGN,
                ast.New<Dot>(r->line, FrameIdent(r->line, frame), v->name), id));
        }
        r->finishes = true;
    }
    for (auto s : r->stores) CheckStmt(s);
    RequireLinearConsumed(frames[tf].varbase, r, "this return", nullptr);
    RunLinearClaims(frames[tf].scopebase);
    NoteExit(tf);
    reachable = false;
}

// ------------------------------------------------------------------
// resume(f) and resume(f, x): a call of the frame type's resume function.

inline Val TypeCheck::CheckResume(Call *c, vector<Node *> &args, Val *precv, TypeExpr *expected) {
    auto entry = MarkFlow();
    Val fv;
    if (precv) fv = *precv;
    else {
        PathScope ps(*this, args[0]);
        Discovering discovering(*this, c);
        fv = CheckV(args[0], nullptr);
    }
    auto ft = fv.type;
    if (ft && ft->kind == TY_REF && !ft->ref->optional) ft = ft->ref->sub;
    if (!ft || ft->kind != TY_STRUCT || !ft->struc->st->coro)
        Error(c, cat("resume takes a coroutine's frame, which a coro fn's literal makes, not a ",
                     ft ? TypeStr(ft) : string("value")));
    auto ci = GetStructInst(ft)->coro;
    auto name = ci->sf->name;
    SettleFrame(ci, c->line);
    if (ci->layout != CoroInst::SETTLED)
        Error(c, cat("coro fn ", name, " is resumed from its own body, directly or through "
                     "what that calls and resumes: a resume is a call of the coroutine, which "
                     "cannot be recursive (coroutines.md 2.2, 4.4)"));
    if (!fv.lvalue && fv.type->kind != TY_REF)
        Error(c, cat("resume takes a frame in storage (a variable, field or element), which it "
                     "runs and updates, not a temporary ", name));
    if (!fv.writable)
        Error(c, cat("resume runs the frame it is given and stores into it: this ", name,
                     " is read-only"));
    auto want = ci->resumetype ? 2u : 1u;
    if (args.size() != want)
        Error(c, ci->resumetype
                     ? cat("coro fn ", name, " declares `resume ", TypeStr(ci->resumetype),
                           "`: resume(frame, value) passes it one")
                     : cat("coro fn ", name, " declares no resume type: resume(frame) takes no "
                           "value"));
    // A literal variant no yield of the coroutine accepts (4.3).
    if (args.size() == 2 && ci->resumetype->kind == TY_ENUM && !ci->acceptsall) {
        SVariant *lit = nullptr;
        if (auto sl = Is<StructLit>(args[1]); sl && sl->type->kind == TY_VARIANT)
            lit = sl->type->var->variant;
        if (auto d = Is<Dot>(args[1])) {
            auto id = Is<Ident>(d->obj);
            if (id && !LookupVar(id->name, id->ns) &&
                ast.LookupEnum(id->name, id->ns) == ci->resumetype->enu->en)
                lit = ci->resumetype->enu->en->FindVariant(d->name);
        }
        auto en = ci->resumetype->enu->en;
        if (lit && lit >= en->variants.data() && lit < en->variants.data() + en->variants.size()) {
            auto vi = (size_t)en->VariantIndex(lit);
            if (vi >= ci->accepted.size() || !ci->accepted[vi]) {
                string accepted;
                for (size_t i = 0; i < ci->accepted.size(); i++)
                    if (ci->accepted[i])
                        Append(accepted, accepted.empty() ? "" : ", ", en->variants[i].name);
                Error(args[1], cat("no yield of coro fn ", name, " accepts ", en->name, ".",
                                   lit->name, ": its yields accept ",
                                   accepted.empty() ? string("nothing") : accepted,
                                   " (coroutines.md 4.3)"));
            }
        }
    }
    // From here it is a call of the resume function, checked from where the
    // call began.
    RewindFlow(entry);
    c->builtin = -1;
    vector<SFunction *> cands = { ci->sf->resumefn };
    Node *nopre = nullptr;
    auto d = Is<Dot>(c->callee);
    auto v = d && precv ? ResolveCall(c, cands, nullptr, "resume", precv, d->obj, entry, nullptr,
                                      expected)
                        : ResolveCall(c, cands, nullptr, "resume", nullptr, nopre, entry, nullptr,
                                      expected);
    // The call's own nodes now, which its caller puts back (CheckUfcsCall).
    args = c->ArgNodes();
    return v;
}

// result(f): a call of the function the coroutine declares for it, which
// reads the results out of a finished frame.
inline Val TypeCheck::CheckResult(Call *c, vector<Node *> &args, Val *precv, TypeExpr *expected) {
    auto entry = MarkFlow();
    Val fv;
    if (precv) fv = *precv;
    else {
        PathScope ps(*this, args[0]);
        Discovering discovering(*this, c);
        fv = CheckV(args[0], nullptr);
    }
    auto ft = fv.type;
    if (ft && ft->kind == TY_REF && !ft->ref->optional) ft = ft->ref->sub;
    if (!ft || ft->kind != TY_STRUCT || !ft->struc->st->coro)
        Error(c, cat("result takes a coroutine's frame, not a ",
                     ft ? TypeStr(ft) : string("value")));
    auto sf = ft->struc->st->coro;
    if (!sf->resultfn)
        Error(c, cat("coro fn ", sf->name, " has no result: it declares none after `->`"));
    auto ci = GetStructInst(ft)->coro;
    SettleFrame(ci, c->line);
    RewindFlow(entry);
    c->builtin = -1;
    vector<SFunction *> cands = { sf->resultfn };
    Node *nopre = nullptr;
    auto d = Is<Dot>(c->callee);
    auto v = d && precv ? ResolveCall(c, cands, nullptr, "result", precv, d->obj, entry, nullptr,
                                      expected)
                        : ResolveCall(c, cands, nullptr, "result", nullptr, nopre, entry, nullptr,
                                      expected);
    args = c->ArgNodes();
    return v;
}

// ------------------------------------------------------------------
// A call of a coroutine (4.4): from another coroutine's body, where it runs
// the callee to its end inside the caller's frame. The call is restated as
// the block
//
//     { var sub# = callee { args };
//       loop { let y#, more# = resume(sub#, resumed#);
//              if !more# { break; }
//              yield y#; }
//       result(sub#) }
//
// so the callee's frame is a local of the caller that lives across the
// yield, kept in the caller's frame like any other, and the callee's yields
// are the caller's. `args` are the arguments, a receiver first; the block
// takes clones of them, and the call keeps them as written.
inline Val TypeCheck::CheckCoroCall(Call *c, SFunction *sf, vector<Node *> args,
                                    TypeExpr *expected) {
    if (!CurCoro())
        Error(c, cat(sf->name, " is a coro fn, which only another coro fn's body calls: start "
                     "one with the literal ", sf->name, " { ... } and run it with resume "
                     "(coroutines.md 4.2)"));
    if (c->trailing) Error(c, cat("coro fn ", sf->name, " takes no function value"));
    if (!c->lowered) {
        auto line = c->line;
        auto b = ast.New<Block>(line);
        b->end = c->end;
        auto lit = ast.New<StructLit>(line, ast.StructOf(sf->frame, c->tyargs, line));
        // What is said of the literal is said of the call, once for the
        // call's every check.
        lit->origin = c->Origin();
        for (auto a : args) {
            FieldInit fi;
            fi.val = a->Clone(ast);
            lit->inits.push_back(fi);
        }
        auto sub = ast.New<VarDecl>(line, true);
        sub->names.push_back("sub#");
        sub->inits.push_back(lit);
        b->stmts.push_back(sub);
        c->lowered = b;
    }
    return CheckLoweredCall(c, sf, expected);
}

inline Val TypeCheck::CheckLoweredCall(Call *c, SFunction *sf, TypeExpr *expected) {
    auto b = c->lowered;
    auto line = c->line;
    c->spec = nullptr;
    c->builtin = -1;
    c->rettypes.clear();
    auto ci = CurCoro();
    PushScope(SK_PLAIN);
    Val v = VoidVal();
    {
        BlockScope bs(*this, b);
        blockpos.back().idx = 0;
        CheckStmt(b->stmts[0]);
        // The callee's frame type is known now, type arguments the literal
        // inferred included, and so is what a resume of it gives: the rest
        // of the block is made once.
        auto sci = GetStructInst(Is<VarDecl>(b->stmts[0])->defs[0]->type)->coro;
        SettleFrame(sci, line);
        if (sci->layout != CoroInst::SETTLED)
            Error(c, cat("coro fn ", sf->name, " is called while its own frame is being laid "
                         "out: a coroutine's frame holds those of the coroutines it calls, so a "
                         "coroutine cannot call itself, directly or through another "
                         "(coroutines.md 4.4)"));
        if (sci->resumetype && (!ci->resumetype || !TypeEq(sci->resumetype, ci->resumetype)))
            Error(c, cat("coro fn ", sf->name, " is resumed with a ", TypeStr(sci->resumetype),
                         ", and coro fn ", ci->sf->name, ", which calls it, ",
                         ci->resumetype ? cat("with a ", TypeStr(ci->resumetype))
                                        : string("with nothing"),
                         ": a called coroutine takes its caller's resume values, or none "
                         "(coroutines.md 4.4)"));
        if (b->stmts.size() == 1) {
            auto res = ast.New<Call>(line, ast.New<Ident>(line, "::resume"));
            res->args.push_back(ast.New<Ident>(line, "sub#"));
            if (sci->resumetype) res->args.push_back(ast.New<Ident>(line, "resumed#"));
            auto step = ast.New<VarDecl>(line, false);
            if (sci->yieldtype) step->names.push_back("y#");
            step->names.push_back("more#");
            step->inits.push_back(res);
            auto body = ast.New<Block>(line);
            body->stmts.push_back(step);
            auto brk = ast.New<Block>(line);
            brk->stmts.push_back(ast.New<Break>(line, nullptr));
            body->stmts.push_back(ast.New<IfExpr>(
                line, ast.New<Unary>(line, T_NOT, ast.New<Ident>(line, "more#")), brk, nullptr));
            auto y = ast.New<Yield>(line, sci->yieldtype ? ast.New<Ident>(line, "y#") : nullptr);
            y->forcall = sf;
            y->forcallinst = sci;
            body->stmts.push_back(y);
            b->stmts.push_back(ast.New<LoopExpr>(line, body));
            if (!sf->rets.empty()) {
                auto rc = ast.New<Call>(line, ast.New<Ident>(line, "::result"));
                rc->args.push_back(ast.New<Ident>(line, "sub#"));
                b->tail = rc;
            }
        }
        for (size_t i = 1; i < b->stmts.size() && reachable; i++) {
            blockpos.back().idx = i;
            CheckStmt(b->stmts[i]);
        }
        blockpos.back().idx = b->stmts.size();
        if (b->tail && reachable) {
            v = CheckValue(b->tail, expected);
            if (auto rc = Is<Call>(b->tail); rc && rc->rettypes.size() > 1)
                Error(c, cat("coro fn ", sf->name, " has ", (int64_t)rc->rettypes.size(),
                             " results, and a call of it gives the first alone in this "
                             "implementation: start it as a frame and read them with "
                             "result(frame)"));
        }
    }
    if (!reachable) v.type = nullptr;
    PopScope();
    CheckBranchRoot(v, CurDepth(), b->tail, "block");
    b->exprtype = v.type ? v.type : ast.voidtype;
    if (v.type && v.type->kind != TY_VOID) c->rettypes.push_back(v.type);
    return v.type ? TempCopy(v) : VoidVal();
}

}  // namespace goose
