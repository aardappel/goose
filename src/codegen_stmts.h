// Goose compiler — codegen's statements (definitions of CodeGen members,
// codegen.h): blocks and scopes, loops with their break and continue paths,
// declarations and assignment, and returns (§7.3, §7.9).
#pragma once

namespace goose {

// A Block's contents without emitting the braces/scope (the caller did).
// The block is a region a stack it grows outside every loop can be cached
// over (TopW), rather than the whole body.
inline void CodeGen::GenBlockInner(Block *b, Dst d, size_t first, int exitscope) {
    termjump = false;
    auto region = MarkBlockBegin();
    if (linedirs) blockends.push_back(b->end.line);
    for (auto i = first; i < b->stmts.size(); ++i) GenStmt(b->stmts[i]);
    if (b->tail && !IsVoidT(b->tail->exprtype) && d.k != DK_DISCARD) {
        termjump = false;
        // An inlined body's tail is a return too: another named result may
        // already occupy its destination, just as at an explicit return.
        auto outer = srcline;
        if (linedirs && b->tail->line.line > 0) srcline = b->tail->line;
        if (exitscope >= 0) GenExitValue(b->tail, exitscope);
        else GenAny(b->tail, d);
        srcline = outer;
    }
    else if (b->tail) {
        termjump = false;
        GenAt(b->tail, Dst {});
    }
    if (termjump) {
        cscopes.back().saves.clear();
        cscopes.back().defers.clear();
    }
    if (linedirs) blockends.pop_back();
    MarkLoopEnd(region);
}

// The argument bindings an inlined call's block starts with (`inline_arg`),
// made in the current scope rather than the block's, as an ordinary call
// makes its arguments in the caller's: a slice or reference argument can
// view a temporary, which the call's value may still view after the block
// exits, through the rest of the statement. Returns how many there are.
inline size_t CodeGen::GenInlineArgs(Block *b) {
    size_t n = 0;
    while (n < b->stmts.size()) {
        auto arg = Is<VarDecl>(b->stmts[n]);
        if (!arg || !arg->inline_arg) break;
        GenStmt2(arg);
        n++;
    }
    return n;
}

inline void CodeGen::GenStmt(Node *n) {
    PushSc(SC_STMT);
    termjump = false;
    // The statement's own restores (PopSc) are its line; what the enclosing
    // statement emits after this one (a loop's step, its closing restores) is
    // the enclosing statement's again.
    auto outer = srcline;
    if (n->line.line > 0) srcline = n->line;
    GenStmt2(n);
    // C compiler bug workaround [msvc-dead-loop-guard], as in CloseLoop.
    if (!termjump) MsvcBugLoopEnd(n);
    if (termjump) {   // Nothing runs after a jump.
        cscopes.back().saves.clear();
        cscopes.back().defers.clear();
    }
    PopSc();
    srcline = outer;
}

// ------------------------------------------------------------------
// Loops. Shape: for (<init>; ; <incr>) { [cond exit] body restores cnt:; }
// Goose break/continue always leave via gotos with explicit watermark
// restores; C break/continue are never emitted for them, so nesting
// inside generated switches stays safe. Every exit path restores only
// the watermarks of declarations it ran past, so the continue label
// sits after the fallthrough restores rather than sharing them.

// The scope of a Goose loop, opened ahead of the C loop or loops that run its
// body: the divisors fixed for the loop (HoistDivisors), declared in front of
// it, its break and continue labels, where its break values go, and its
// region for top caching.
inline CodeGen::OpenedLoop CodeGen::OpenLoop(Block *bodyb, Node *cond,
                                             const vector<const VarDef *> &binders,
                                             const Dst &d) {
    OpenedLoop lp;
    lp.body = bodyb;
    // A divisor's magic number is a C local, which a yield does not keep.
    if (!HasYield(bodyb) && !HasYield(cond)) lp.divisors = HoistDivisors(bodyb, cond, binders);
    PushSc(SC_LOOP);
    lp.si = (int)cscopes.size() - 1;
    cscopes[lp.si].brklbl = Lbl();
    cscopes[lp.si].cntlbl = Lbl();
    EnterDst(lp.si, d);
    lp.loopid = MarkLoopBegin();
    return lp;
}

// Closes a loop's scope after its last C loop: the break label follows where
// a break used it, and the loop's divisors retire.
inline void CodeGen::CloseLoop(const OpenedLoop &lp) {
    assert(lp.si == (int)cscopes.size() - 1);
    auto usedbrk = cscopes[lp.si].usedbrk;
    auto brklbl = cscopes[lp.si].brklbl;
    cscopes[lp.si].saves.clear();   // Restores already emitted in-loop.
    cscopes[lp.si].defers.clear();
    PopSc();
    if (usedbrk) L(brklbl, ":;");
    // C compiler bug workaround [msvc-dead-loop-guard]. It has to stand behind
    // the label: a loop left by a jump to it goes straight on to the next one.
    MsvcBugLoopEnd(lp.body);
    MarkLoopEnd(lp.loopid);
    for (auto &k : lp.divisors) divmagic.erase(k);
    termjump = false;
}

inline void CodeGen::GenLoopBody(const function<void()> &condexit, Block *bodyb, Dst d,
                                 const string &forhead, Node *cond, size_t first,
                                 vector<const VarDef *> binders) {
    auto lp = OpenLoop(bodyb, cond, binders, d);
    L(forhead.empty() ? "for (;;) {" : forhead);
    ind++;
    // The condition is the loop's exit, a branch that stays, so only the
    // body's && and || may take the unconditional form.
    if (condexit) condexit();
    cscopes[lp.si].straight = StraightCode(bodyb) && (!cond || StraightCode(cond));
    GenBodyCopy(bodyb, lp.si, first);
    ind--;
    L("}");
    CloseLoop(lp);
}

// Whether n can compile to straight-line code once its ifs are converted:
// no loop, call, break, continue or return in it, which is the loop body a C
// compiler if-converts and vectorizes.
inline bool CodeGen::StraightCode(Node *n) {
    if (!n) return true;
    if (Is<While>(n) || Is<ForLoop>(n) || Is<LoopExpr>(n) || Is<Call>(n) || Is<Break>(n) ||
        Is<Continue>(n) || Is<Return>(n))
        return false;
    auto ok = true;
    n->Children([&](Node *ch) { ok = ok && StraightCode(ch); });
    return ok;
}

// Whether n, where it runs, calls a recursive function: a call the C compiler
// cannot inline away, across which everything live is in a callee-saved
// register or spilled.
inline bool CodeGen::CallsRecursive(Node *n) {
    if (!n) return false;
    if (auto c = Is<Call>(n)) {
        if (c->spec && c->spec->sf && c->spec->sf->isrec) return true;
        for (auto s : c->dispatch)
            if (s && s->sf && s->sf->isrec) return true;
    }
    auto found = false;
    RunChildren(n, [&](Node *ch) { found = found || CallsRecursive(ch); });
    return found;
}

// Whether the code being emitted is in a loop StraightCode accepts, the
// innermost one around it in this function.
inline bool CodeGen::InStraightLoop() {
    for (auto i = (int)cscopes.size() - 1; i >= 0; i--) {
        if (cscopes[i].kind == SC_LOOP) return cscopes[i].straight;
        if (cscopes[i].kind == SC_FN) return false;
    }
    return false;
}

// n as the division it computes, if it is a `/` or `%`, or a `/=` or `%=`,
// whose dividend is its target's old value (a reference's pointee where it
// writes that).
inline bool CodeGen::AsDivision(Node *n, Division &dv) {
    if (auto b = Is<Binary>(n); b && (b->op == T_DIV || b->op == T_MOD)) {
        dv = { b->op, b->left->exprtype, b->right, b->nonneg, b->safediv };
        return true;
    }
    if (auto a = Is<Assign>(n); a && (a->op == T_DIVEQ || a->op == T_MODEQ)) {
        auto t = a->lval->exprtype;
        if (a->pointee && t && t->kind == TY_REF) t = t->ref->sub;
        dv = { a->op == T_DIVEQ ? T_DIV : T_MOD, t, a->rhs, false, a->safediv };
        return true;
    }
    return false;
}

// An unsigned division, or a signed one BCE found to be of nonnegative
// operands (Division::nonneg), by a divisor DivisorKey names, which
// HoistDivisors may find a loop cannot change.
inline bool CodeGen::LoopDivisible(const Division &dv) {
    auto t = dv.t;
    if (!t || t->kind != TY_INT || t->intstorage == IS_VARINT) return false;
    if (!IsUnsigned(t->intstorage) && !dv.nonneg) return false;
    auto rt = dv.divisor->exprtype;
    return rt && rt->kind == TY_INT && !DivisorKey(dv.divisor).empty();
}

// Whether a LoopDivisible division's operands, of the dividend's type, fit
// in 32 bits, for a 32-bit magic: the high half of a 32x32 product, which a
// C compiler vectorizes, where it keeps a 64x64 one scalar.
inline bool CodeGen::NarrowDivision(const Division &dv) {
    return IntBits(dv.t->intstorage) <= 32;
}

// What HoistDivisors files a LoopDivisible division's magic under: its
// divisor's DivisorKey, distinct for a NarrowDivision, which takes a 32-bit
// magic.
inline string CodeGen::DivisionKey(const Division &dv, const VarDef **root, bool *path) {
    auto k = DivisorKey(dv.divisor, root, path);
    return NarrowDivision(dv) ? cat(k, " u32") : k;
}

// A division of l by a divisor fixed for an enclosing loop (HoistDivisors):
// the high half of a product by its magic number, unless gs_divu_gen found
// none to give. `plain`, the division by the divisor itself, where no loop
// fixed it; its argument says that it is an arm of the result here (DivX).
inline string CodeGen::FixedDivX(const Division &dv, const string &l,
                                 const function<string(bool)> &plain, Line line) {
    auto key = LoopDivisible(dv) ? DivisionKey(dv) : string();
    auto dm = key.empty() ? divmagic.end() : divmagic.find(key);
    if (dm == divmagic.end()) return plain(false);
    auto &mg = dm->second;
    auto ct = CT(dv.t);
    auto lc = cat("(", ct, ")(", l, ")");
    auto w = mg.narrow ? "uint32_t" : "uint64_t";
    auto q = cat(mg.narrow ? "gs_divu32_q(" : "gs_divu_q(", "(", w, ")(", lc, "), ", mg.magic, ", ",
                 mg.more, ")");
    auto fast = dv.op == T_DIV ? q : cat("(", w, ")(", lc, ") - ", q, " * ", mg.val);
    // Where only a zero divisor goes without, the plain division would fail.
    // Failing outright leaves a test of the loop-invariant `more` that gcc
    // takes out of the loop; the plain division's own zero test would be a
    // loop exit after which the loop's stores might not run, which keeps gcc
    // from holding them in registers (and from vectorizing the loop). A wide
    // magic is missing only for a zero divisor too where the C compiler has
    // 128-bit products, and there the plain division is dead code, which
    // keeps its GS_DIVQ (C compiler bug workaround [clang-uniform-division])
    // out of a loop that clang would otherwise leave scalar for it.
    auto loc = dv.safediv ? DebugLocArgs(line) : LocArgs(line, AB_DIVISION);
    auto fail = cat("(gs_divfail(", loc, "), 0)");
    auto slow = mg.zeronone   ? fail
                : mg.u128none ? cat("(GS_HAVE_U128 ? ", fail, " : ", plain(true), ")")
                              : plain(true);
    return Checked(ct, cat("(", ct, ")(", mg.more, " != GS_DIVU_NONE ? ", fast, " : ", slow, ")"));
}

// What a divisor a loop may fix is known by, or "" where it is none: an
// integer variable, a field of a fixed-size struct variable (or of a field
// of one, and so on), or an integer conversion of one of those. `root` gets
// the variable and `path` whether fields lead from it to the value.
inline string CodeGen::DivisorKey(Node *n, const VarDef **root, bool *path) {
    auto isint = [](TypeExpr *t) { return t && t->kind == TY_INT && t->intstorage != IS_VARINT; };
    if (!n || fillvalues.count(n)) return "";
    if (auto id = Is<Ident>(n)) {
        auto vd = id->vdef;
        if (!vd || !vd->type) return "";
        if (!isint(vd->type) && (vd->type->kind != TY_STRUCT || !IsFix(vd->type))) return "";
        if (root) *root = vd;
        if (path) *path = false;
        // A named constant such as ~3 has a different value at each
        // unsigned width, even where both divisions use a 32-bit magic.
        if ((vd->constlit || vd->unsized) && isint(id->exprtype))
            return cat("v", (uintptr_t)vd, " ", IntStorageName(id->exprtype->intstorage));
        return cat("v", (uintptr_t)vd);
    }
    if (auto d = Is<Dot>(n)) {
        auto ot = d->obj->exprtype;
        if (!d->IsField() || !ot || ot->kind != TY_STRUCT || !IsFix(ot)) return "";
        auto k = DivisorKey(d->obj, root, path);
        if (k.empty()) return "";
        if (path) *path = true;
        return cat(k, ".", d->fieldidx);
    }
    if (auto c = Is<AsCast>(n)) {
        // A conversion into an index type checks against its array, which
        // no hoisted divisor condition stands in for (§3.11).
        if (!isint(c->totype) || !isint(c->child->exprtype) || c->totype->ix) return "";
        auto k = DivisorKey(c->child, root, path);
        if (k.empty()) return "";
        return cat("(", k, c->unchecked ? " as! " : " as ", IntStorageName(c->totype->intstorage),
                   ")");
    }
    return "";
}

// The value of a divisor DivisorKey names, computed ahead of a loop without
// the checks of its conversions: `ok` gets the condition under which none
// of them would fail (or stays "1"), and the value is used only under it.
inline string CodeGen::DivisorValue(Node *n, string &ok) {
    auto c = Is<AsCast>(n);
    if (!c || c->totype->ix) return GenX(n);
    auto x = DivisorValue(c->child, ok);
    auto st = c->child->exprtype;
    auto is = c->totype->intstorage;
    string cond;
    if (!c->unchecked && !TEq(st, c->totype)) {
        // As AsCast::CgX checks it.
        auto [lo, hi] = IntRange(is);
        if (st->intstorage == IS_U64) {
            if (is != IS_U64) cond = cat("(uint64_t)(", x, ") <= ", (uint64_t)hi, "ULL");
        } else {
            auto [slo, shi] = IntRange(st->intstorage);
            if (slo < lo) cond = cat("(int64_t)(", x, ") >= ", IntStr(lo));
            if (shi > hi)
                cond = cat(cond, cond.empty() ? "" : " && ", "(int64_t)(", x, ") <= ", IntStr(hi));
        }
    }
    if (!cond.empty()) ok = ok == "1" ? cond : cat(ok, " && ", cond);
    return cat("(", IntCT(is), ")(", x, ")");
}

// The variables of the specialization being emitted that a reference is
// made to anywhere in it, whose storage may then change where no assignment
// names them: the roots of `&` paths (written, or made where an lvalue binds
// by reference, §4.1), of `.=` bindings, of what a by-reference `for` or
// `match` binding or a function value's reference parameter is bound to,
// and of what a user `format` overload is handed (§3.7). An operand that is
// no path counts every variable it names.
inline const set<const VarDef *> &CodeGen::RefdLocals() {
    assert(curspec);
    if (refdspec == curspec) return refdlocals;
    refdspec = curspec;
    refdlocals.clear();
    function<void(Node *)> all = [&](Node *n) {
        if (!n) return;
        if (auto id = Is<Ident>(n); id && id->vdef) refdlocals.insert(id->vdef);
        RunChildren(n, all);
    };
    auto mark = [&](Node *n) {
        while (n) {
            if (auto id = Is<Ident>(n)) {
                if (id->vdef) refdlocals.insert(id->vdef);
                return;
            }
            if (auto d = Is<Dot>(n)) n = d->obj;
            else if (auto ix = Is<Index>(n)) n = ix->obj;
            else if (auto sl = Is<SliceExpr>(n)) n = sl->obj;
            else if (auto u = Is<Unary>(n)) n = u->child;
            else return all(n);
        }
    };
    function<void(Node *)> walk = [&](Node *n) {
        if (!n) return;
        if (auto u = Is<Unary>(n); u && u->op == T_BITAND) mark(u->child);
        if (auto vd = Is<VarDecl>(n); vd && vd->byref) for (auto i : vd->inits) mark(i);
        if (auto a = Is<Assign>(n); a && a->op == T_DOTASSIGN) mark(a->rhs);
        if (auto fl = Is<ForLoop>(n);
            fl && (fl->iterkind == IK_ARRAY || fl->iterkind == IK_SLICE) &&
            !(fl->vdef && fl->vdef->copybind))
            mark(fl->iter);
        if (auto me = Is<MatchExpr>(n))
            for (auto &arm : me->arms) if (arm.pat.byref) mark(me->scrutinee);
        if (auto c = Is<Call>(n)) {
            if (!c->fmtspecs.empty()) for (auto a : c->ArgNodes()) all(a);
            for (size_t i = 0; i < c->fvparams.size() && i < c->args.size(); i++) {
                auto pt = c->fvparams[i]->type;
                if (pt && (pt->kind == TY_REF || pt->kind == TY_SLICE)) mark(c->args[i]);
            }
        }
        RunChildren(n, walk);
    };
    walk(curspec->body);
    return refdlocals;
}

// The divisions in a loop by a divisor the loop cannot change (LoopDivisible:
// a `/` or `%`, or a `/=` or `%=`) multiply by a magic number computed here,
// ahead of the loop, once for every loop nested in it as well (FixedDivX): a
// hardware division takes several times as long as a multiply and a shift.
// The divisor is a variable bound before the loop -- named already, and bound
// nowhere inside, nor by the loop itself (`binders`, a `for`'s variables) --
// or fields of one, or a conversion of either, and the loop (its condition
// included) writes nothing of that variable. Nothing else may: no reference
// is made to the variable anywhere in the function (RefdLocals), nor may
// another function's code reach it (captured, or a function's named result
// built at its destination). A global, which other functions' code may
// write, or a variable of global initialization code, which RefdLocals does
// not see, counts only as an integer `let` no writable reference is bound to
// (VarDef::refwrite). A conversion that would fail leaves the divisions
// plain, to fail where and when one runs. Returns the divisors it adds to
// divmagic, for the loop to retire. Tail-recursion elimination turns
// self-calls into a loop that assigns the parameters each round
// (optimize_tre.h), which is a write.
inline vector<string> CodeGen::HoistDivisors(Block *loopbody, Node *cond,
                                             const vector<const VarDef *> &binders) {
    vector<string> added;
    set<const VarDef *> inner(binders.begin(), binders.end());
    vector<Division> divs;
    function<void(Node *)> all = [&](Node *n) {
        if (!n) return;
        if (auto id = Is<Ident>(n); id && id->vdef) inner.insert(id->vdef);
        RunChildren(n, all);
    };
    // The variable a written place lies in; every one an lvalue names that
    // is no path.
    auto written = [&](Node *n) {
        while (n) {
            if (auto id = Is<Ident>(n)) {
                if (id->vdef) inner.insert(id->vdef);
                return;
            }
            if (auto d = Is<Dot>(n)) n = d->obj;
            else if (auto ix = Is<Index>(n)) n = ix->obj;
            else if (auto sl = Is<SliceExpr>(n)) n = sl->obj;
            else if (auto u = Is<Unary>(n)) n = u->child;
            else return all(n);
        }
    };
    function<void(Node *)> walk = [&](Node *n) {
        if (!n || Is<FnDecl>(n) || Is<FunVal>(n)) return;
        if (auto vd = Is<VarDecl>(n)) for (auto d : vd->defs) inner.insert(d);
        if (auto a = Is<Assign>(n)) written(a->lval);
        if (auto a = Is<IncDec>(n)) written(a->lval);
        if (auto fl = Is<ForLoop>(n)) { inner.insert(fl->vdef); inner.insert(fl->idxdef); }
        if (auto me = Is<MatchExpr>(n)) for (auto &arm : me->arms) inner.insert(arm.binder);
        if (auto c = Is<Call>(n)) {
            for (auto p : c->fvparams) inner.insert(p);
            if (c->builtin >= 0 && (BuiltinByKind(c->builtin).flags & BF_WRITE))
                written(c->FirstArg());
        }
        if (Division dv; AsDivision(n, dv) && LoopDivisible(dv)) divs.push_back(dv);
        RunChildren(n, walk);
    };
    walk(loopbody);
    walk(cond);
    for (auto &dv : divs) {
        const VarDef *root = nullptr;
        auto path = false;
        auto key = DivisionKey(dv, &root, &path);
        if (divmagic.count(key) || inner.count(root) || root->captured || root->refwrite ||
            nrvo.count(root))
            continue;
        if (root->isglobal || !curspec) {
            if (path || root->isvar || !(root->isglobal ? gnames : vnames).count(root)) continue;
        } else if (!vnames.count(root) || RefdLocals().count(root)) {
            continue;
        }
        auto ok = string("1");
        auto x = DivisorValue(dv.divisor, ok);
        auto v = T(), m = T(), more = T();
        auto narrow = NarrowDivision(dv);
        auto w = narrow ? "uint32_t" : "uint64_t";
        auto gen = narrow ? "gs_divu32_gen(" : "gs_divu_gen(";
        L("uint8_t ", more, ";");
        L(w, " ", v, " = (", w, ")(", x, ");");
        if (ok == "1") L(w, " ", m, " = ", gen, v, ", &", more, ");");
        else L(w, " ", m, " = (", ok, ") ? ", gen, v, ", &", more, ") : (", more,
               " = GS_DIVU_NONE, 0);");
        divmagic[key] = { v, m, more, narrow, narrow && ok == "1", !narrow && ok == "1" };
        added.push_back(key);
    }
    return added;
}

inline void CodeGen::GenBreakPath(Node *val) {
    auto si = -1;
    for (auto i = (int)cscopes.size() - 1; i >= 0; i--) {
        if (cscopes[i].kind == SC_LOOP || cscopes[i].kind == SC_BLOCK) { si = i; break; }
        if (cscopes[i].kind == SC_FN) break;
    }
    assert(si >= 0);
    EmitExitRestores(si, val ? GenExitValue(val, si) : "");
    cscopes[si].usedbrk = true;
    L("goto ", cscopes[si].brklbl, ";");
    termjump = true;
}

// ------------------------------------------------------------------
// Loops in blocks (ForLoop::stripk, ForLoop::sumred; optimize_loops.h).

// A local a body copy can declare again under a name of its own: one held
// in the C frame, which no other function reaches and which is no named
// result built at the destination.
inline bool CodeGen::DupLocal(VarDef *v) {
    return !v || (v->type && IsFix(v->type) && !IsLargeFixed(v->type) && !v->captured &&
                  !v->reusable && !nrvo.count(v));
}

// Whether a body can be emitted twice. Paths to variable-size storage are
// fine; a value of variable size built in the body, a nested function or a
// function value, and the locals DupLocal refuses are not.
inline bool CodeGen::Dupable(Node *n) {
    if (!n) return true;
    // A yield has one label, where its resume continues.
    if (Is<FunVal>(n) || Is<FnDecl>(n) || Is<Yield>(n)) return false;
    auto path = Is<Ident>(n) || Is<Dot>(n) || Is<Index>(n);
    auto t = n->exprtype;
    if (!path && t && t->kind != TY_VOID &&
        (t->kind == TY_FN || !IsFix(t) || IsLargeFixed(t)))
        return false;
    auto ok = true;
    if (auto vd = Is<VarDecl>(n)) for (auto v : vd->defs) ok = ok && DupLocal(v);
    if (auto fl = Is<ForLoop>(n)) ok = DupLocal(fl->vdef) && DupLocal(fl->idxdef);
    if (auto me = Is<MatchExpr>(n)) for (auto &arm : me->arms) ok = ok && DupLocal(arm.binder);
    if (auto c = Is<Call>(n)) for (auto p : c->fvparams) ok = ok && DupLocal(p);
    RunChildren(n, [&](Node *ch) { ok = ok && Dupable(ch); });
    return ok;
}

// The number of iterations a loop's body runs in a block, or 0 where it runs
// them one at a time. The caller has checked that the iteration count is
// fixed at entry.
inline int CodeGen::BlockSize(ForLoop *f) {
    if (f->par || f->backwards) return 0;   // Marked and reversed loops need one plain for.
    if (!f->stripk && !f->sumred) return 0;
    if (!DupLocal(f->vdef) || !DupLocal(f->idxdef) || !Dupable(f->body)) return 0;
    return f->stripk ? f->stripk : SUMBLOCK;
}

// Whether at least k iterations are left of a range whose counter ctr, of
// type ct, runs below hi: hi - ctr >= k, where the subtraction can overflow
// neither in C nor in the counter's own type. A counter that started at 0
// is never negative.
inline string CodeGen::AtLeastLeft(TypeExpr *ct, const string &hi, const string &ctr, int k,
                                   bool fromzero) {
    if (IntBits(ct->intstorage) < 64) return cat("(int64_t)", hi, " - (int64_t)", ctr, " >= ", k);
    if (IsUnsigned(ct->intstorage)) return cat(ctr, " < ", hi, " && ", hi, " - ", ctr, " >= ", k);
    if (fromzero) return cat(hi, " - ", ctr, " >= ", k);
    return cat(ctr, " < ", hi, " && (uint64_t)", hi, " - (uint64_t)", ctr, " >= ", k);
}

// One copy of a loop's body, from its statement `first` on, in the C loop the
// caller opened, ending where a continue in it lands.
inline void CodeGen::GenBodyCopy(Block *bodyb, int si, size_t first) {
    termjump = false;
    for (auto i = first; i < bodyb->stmts.size(); i++) GenStmt(bodyb->stmts[i]);
    if (bodyb->tail) GenStmt(bodyb->tail);
    if (!termjump) EmitRestores(cscopes[si]);
    if (cscopes[si].usedcnt) L(cscopes[si].cntlbl, ":;");
}

// `while (<more>) { k iterations }`, then `for (; <cond>; <step>)` for the
// rest; `bind` declares an iteration's loop variables, and `step` advances
// them. The two copies of the body share one Goose loop scope, so a break in
// either leaves both and a divisor fixed for the loop serves both, while each
// has its own continue label. Without `tail`, where a count from 0 is a
// constant multiple of k, the blocks run every iteration and the rest is
// left out: it would never run, and gcc warns about such a loop (#210).
//
// Strip-mined (stripk), the block is a loop of k iterations whose counter is
// the value of every `i % k` the body takes. An in-order sum (sumred)
// computes the block's k terms into a local array, then adds them to the sum
// one after another, as the loop would have.
inline void CodeGen::GenBlocked(ForLoop *f, int k, const string &more, const string &step,
                                const function<void()> &bind, const string &cond, bool tail) {
    auto lp = OpenLoop(f->body, nullptr, { f->vdef, f->idxdef }, Dst {});
    auto si = lp.si;
    cscopes[si].straight = StraightCode(f->body);
    {
        NameScope ns(*this);
        L(f->stripk ? "/* loop shape: strip-mined by " : "/* loop shape: sum terms in blocks of ",
          k, " */");
        L("while (", more, ") {");
        ind++;
        auto l = T();
        auto inner = cat("for (int64_t ", l, " = 0; ", l, " < ", k, "; ", l, "++, ", step, ") {");
        if (f->stripk) {
            L(inner);
            ind++;
            bind();
            for (auto m : f->lanemods) substs[m] = cat("((", CT(m->exprtype), ")", l, ")");
            GenBodyCopy(f->body, si);
            for (auto m : f->lanemods) substs.erase(m);
            ind--;
            L("}");
        } else {
            auto a = Is<Assign>(f->body->stmts.empty() ? f->body->tail : f->body->stmts[0]);
            auto sum = GenLoc(a->lval);
            auto terms = T();
            L(CT(sum.t), " ", terms, "[", k, "];");
            L(inner);
            ind++;
            bind();
            PushSc(SC_STMT);
            termjump = false;
            auto r = GenX(a->rhs);
            L(terms, "[", l, "] = ", r, ";");
            PopSc();
            termjump = false;
            EmitRestores(cscopes[si]);
            ind--;
            L("}");
            auto l2 = T();
            L("for (int64_t ", l2, " = 0; ", l2, " < ", k, "; ", l2, "++) ", sum.s, " = ", sum.s,
              " + ", terms, "[", l2, "];");
        }
        ind--;
        L("}");
    }
    if (tail) {
        cscopes[si].saves.clear();
        cscopes[si].defers.clear();
        cscopes[si].usedcnt = false;
        cscopes[si].cntlbl = Lbl();
        L("for (; ", cond, "; ", step, ") {");
        ind++;
        bind();
        GenBodyCopy(f->body, si);
        ind--;
        L("}");
    }
    CloseLoop(lp);
}

// ------------------------------------------------------------------
// Exits delivering a value. A return, a break with a value and the catch of
// a long-distance return build their value at the top of the stack they
// deliver it to, and the receiver expects it where that top was when the
// function, inlined body or loop was entered. What a construction still
// under way has placed there since -- part of a literal, a claimed length
// prefix, an inlined callee's named result -- or, below a `return from`,
// what the unwound calls had built in the destination the target handed
// them, sits in front of the value: it is moved down over that, and the
// top follows it.

// Scope si receives exit values at d: what is open on its stack now, and
// the point its top on entry gets declared at if an exit needs it.
inline void CodeGen::EnterDst(int si, const Dst &d) {
    auto &s = cscopes[si];
    s.dst = d;
    if (d.k != DK_STACK) return;
    s.open0 = openat[d.s];
    s.topat = body.size();
    s.topind = ind;
}

// Declares `name` as stk's top at body offset `at`, where its scope begins,
// and shifts the offsets recorded by scopes that begin after it.
inline void CodeGen::DeclareTop0(size_t at, int indent, const string &name, const string &stk) {
    string line((size_t)indent * 4, ' ');
    Append(line, "uint8_t *", name, " = ", Top(stk), ";\n");
    body.insert(at, line);
    for (auto &s : cscopes) if (s.topat > at) s.topat += line.size();
}

inline string CodeGen::ScopeTop0(int si) {
    auto &s = cscopes[si];
    if (s.top0.empty()) {
        s.top0 = T();
        DeclareTop0(s.topat, s.topind, s.top0, s.dst.s);
    }
    return s.top0;
}

inline string CodeGen::DstTop0(size_t i) {
    if (dsttop0.size() <= i) dsttop0.resize(i + 1);
    if (dsttop0[i].empty()) {
        dsttop0[i] = T();
        DeclareTop0(0, 1, dsttop0[i], cat("gs_dst", i));
    }
    return dsttop0[i];
}

// An inlined body's named result reaching the destination it was bound to
// (OpenIbNrvo) is in place already: building it there writes only its
// count or its prefix. Returns its binding, or null for any other value.
inline const CodeGen::NrvoDest *CodeGen::NrvoBoundAt(Node *val, const string &stk,
                                                      const string &lenlv) {
    auto id = Is<Ident>(val);
    if (!id || !id->vdef) return nullptr;
    auto it = nrvo.find(id->vdef);
    if (it == nrvo.end() || !it->second.inlined || it->second.stk != stk ||
        it->second.lenlv != lenlv)
        return nullptr;
    return &it->second;
}

// Where an exit's value will start on stk, taken before it is built when a
// construction opened there since the exit's scope was entered (open0) may
// have placed something in front of it; "" when none can have.
inline string CodeGen::ExitStart(Node *val, const string &stk, const string &lenlv, int open0) {
    if (openat[stk] <= open0 || NrvoBoundAt(val, stk, lenlv)) return "";
    auto start = T();
    L("uint8_t *", start, " = ", Top(stk), ";");
    return start;
}

// The value built from `start` up to stk's top moves down to top0; a frame
// object's tail header, which lenlv receives, follows its elements.
inline void CodeGen::LandValue(const string &stk, const string &top0, const string &start,
                               TypeExpr *t, const string &lenlv) {
    L("if (", start, " != ", top0, ") {");
    ind++;
    auto n = T();
    L("int64_t ", n, " = (int64_t)(", Top(stk), " - ", start, ");");
    L("memmove(", top0, ", ", start, ", (size_t)", n, ");");
    L(TopW(stk), " = ", top0, " + ", n, ";");
    if (t && IsFrameObj(t)) {
        auto th = FoTailHdr(t, lenlv);
        L(th, ".base = ", top0, " + (", th, ".base - ", start, ");");
    }
    ind--;
    L("}");
}

// A break's value, or a return's leaving an inlined body, for scope si.
// Returns the stack it was landed on, "" where it is on none.
inline string CodeGen::GenExitValue(Node *val, int si) {
    auto d = cscopes[si].dst;
    if (d.k == DK_BRANCH) {
        GenBranch(val, d.when, d.s, d.exitscope);
        return "";
    }
    if (d.k != DK_STACK || !NrvoBoundAt(val, d.s, d.lenlv)) NoSelfRelCopy(val);
    else AbandonElems(d.s, si);
    auto start = d.k == DK_STACK ? ExitStart(val, d.s, d.lenlv, cscopes[si].open0) : "";
    GenAny(val, d);
    if (!start.empty())
        LandValue(d.s, ScopeTop0(si), start, d.t ? d.t : val->exprtype, d.lenlv);
    return d.k == DK_STACK ? d.s : "";
}

// ------------------------------------------------------------------
// Declarations and assignment.

inline void CodeGen::BindLocal(VarDef *d, Node *init, bool forlocal) {
    // An alias reads the variable it stands for; its initializer names that
    // variable and does nothing else.
    if (refalias.count(d)) {
        aliasbound.insert(d);
        return;
    }
    // An inlined body's named result living at the block's destination.
    if (auto it = ibfixed.find(d); it != ibfixed.end()) {
        vnames[d] = it->second;
        if (init) GenAny(init, FreshLv(it->second, d->type));
        return;
    }
    auto name = LocalName(d);
    auto t = d->type;
    if (IsRoot(t)) {
        auto sl = Is<StructLit>(init);
        assert(sl && sl->sinst->st->isroot);
        L(CT(t), " ", name, " = { 0 };");
        for (size_t i = 0; i < d->components.size(); i++) {
            auto c = d->components[i];
            if (!c) continue;
            BindLocal(c, sl->InitFor((int)i), forlocal);
            Ident id(c->line, c->name);
            id.vdef = c;
            id.exprtype = c->type;
            auto ref = c->type->kind == TY_REF ? cat("&", VarLoc(c).s)
                                              : GenRefVal(&id, init->line);
            L(name, ".", Sanitize(sl->sinst->st->fields[i].name), " = ", ref, ";");
        }
        return;
    }
    if (IsResz(t) || IsBytesT(t)) {
        assert(init);
        auto dst = DeclStackLocal(d, forlocal);
        GenConstruct(init, dst.s, dst.t, dst.lenlv);
        return;
    }
    if (LargeFixedOnStack(t)) {
        FixedLocal(t, name, "", forlocal);
        vnames[d] = name;
        // The variable being declared is no one else's yet (Dst::fresh).
        if (init) GenAny(init, FreshLv(name, t));
        return;
    }
    if (!init) {
        L(VarCT(d), " ", name, ";");
        return;
    }
    if (PrefVar(d)) {
        L("gs_pref ", name, " = ", GenPrefVal(init), ";");
        return;
    }
    // A relative reference variable holds the offset (§3.9): whatever the
    // initializer, its value is the plain reference to encode.
    if (IsRelRef(t)) {
        L(CT(t), " ", name, ";");
        EmitRelStoreAt(cat("(uint8_t *)&", name), t, GenX(init), init->line, true,
                       RelValue(init));
        return;
    }
    // Literals holding relative references, and slices, construct into the
    // variable itself rather than through an initializer copy.
    if (IsCtl(init) || Is<Call>(init) || (Is<SliceExpr>(init) && t->kind == TY_SLICE) ||
        ((Is<StructLit>(init) || Is<ArrayLit>(init)) && HasRelRef(t))) {
        L(CT(t), " ", name, ";");
        GenAny(init, FreshLv(name, t));
        return;
    }
    if (IsStaticLimited(t)) {
        L(CT(t), " ", name, ";");
        if (GenIntoLimited(init, t, name, false)) return;
        L(name, " = ", GenXD(init, t), ";");
        return;
    }
    auto ct = CT(t), x = GenXD(init, t);
    L(ct, " ", name, " = ", x, ";");
}

// Declares the local `d` of a resizable or bytes type -- a resizable's
// header or frame object, a reusable pool's freelist beside it, a bytes
// value's base pointer -- at the top of a data stack of its own, or of its
// destination's for a named result, and returns where its value is built.
inline Dst CodeGen::DeclStackLocal(VarDef *d, bool forlocal) {
    auto name = LocalName(d);
    auto t = d->type;
    auto resz = IsResz(t);
    if (resz) EmitCoreTypes();
    string stk;
    auto nit = nrvo.find(d);
    if (nit != nrvo.end()) {
        auto &nd = nit->second;
        stk = nd.stk;
        if (resz) {
            // The receiving prefix goes in front of the elements, so its
            // bytes are claimed before the first one lands. A varint takes
            // one byte here and is widened at the return only if the count
            // does not fit (EmitPrefixPatch).
            if (nd.prefix) {
                nd.pref = T();
                L("uint8_t *", nd.pref, " = ", Top(stk), ";");
                Bump(stk, cat(PrefixBytes(nd.at)));
            }
            nd.hdr = name;
        }
        // A return of another value finds it in front (ExitStart).
        if (!nd.inlined) openat[stk]++;
    } else {
        stk = AllocStk(forlocal);
    }
    vstk[d] = stk;
    // A named result lives at the destination, which outlives us: no
    // watermark to restore there.
    auto own = nit == nrvo.end();
    if (!resz) {
        L("uint8_t *", name, " = ", Top(stk), ";");
        if (own) SaveBase(forlocal, stk, name);
        return Dst { DK_STACK, stk, t };
    }
    if (IsFrameObj(t)) {
        L(CT(t), " ", name, ";");
        if (own) {
            // The watermark is set before the literal builds the fixed fields
            // in front of the tail: one of them can leave the function
            // (`return ... from`), whose exit restores the stack from it.
            auto base = cat(FoTailHdr(t, name), ".base");
            L(base, " = ", Top(stk), ";");
            SaveBase(forlocal, stk, base);
        }
        return Dst { DK_STACK, stk, t, name };
    }
    L("gs_rhdr ", name, " = { ", Top(stk), ", 0 };");
    if (own) SaveBase(forlocal, stk, cat(name, ".base"));
    if (d->reusable) {
        // Companion freelist: free slot indices on their own stack.
        auto flstk = AllocStk(forlocal);
        auto fln = Unique2(cat(name, "_fl"));
        L("gs_rhdr ", fln, " = { ", Top(flstk), ", 0 };");
        SaveBase(forlocal, flstk, cat(fln, ".base"));
        vpool[d] = { fln, flstk };
    }
    return Dst { DK_STACK, stk, t, cat(name, ".len") };
}

// A gs_pref value from a &pool expression or another pool reference, or
// from a construct choosing among pools of one kind (MergeVals keeps the
// bits they share), which each branch builds into one temporary.
inline string CodeGen::GenPrefVal(Node *n) {
    if (IsCtl(n)) {
        auto t = T();
        L("gs_pref ", t, ";");
        GenAny(n, Dst { DK_LVALUE, t, n->exprtype, "", true });
        return t;
    }
    if (auto u = Is<Unary>(n); u && u->op == T_BITAND) {
        if (auto id = Is<Ident>(u->child); id && id->vdef && id->vdef->reusable) {
            auto vd = id->vdef;
            auto pit = vpool.find(vd);
            auto git = gpools.find(vd);
            // A captured pool arrives as a gs_pref (VarLoc).
            if (pit == vpool.end() && git == gpools.end()) return VName(vd);
            auto &pl = pit != vpool.end() ? pit->second : git->second;
            auto t = T();
            L("gs_pref ", t, " = { &", HdrLv(vd), ", ", VStkOf(vd), ", &", pl.first,
              ", ", pl.second, " };");
            return t;
        }
        auto lv = GenLoc(u->child);
        if (lv.t->kind != TY_REF || !lv.ispref)
            Fail(n->line, "cannot form a reusable pool reference here");
        return lv.s;
    }
    if (auto id = Is<Ident>(n); id && id->vdef && PrefVar(id->vdef)) {
        return fvptr.count(id->vdef) ? cat("(*", VName(id->vdef), ")")
                                     : VName(id->vdef);
    }
    Fail(n->line, "cannot form a reusable pool reference from this expression");
}

inline void CodeGen::GenRelAssign(Loc lv, Node *lval, Node *rhs, Line ln) {
    auto rv = GenX(rhs);
    // Varint-width relative references are construction-only (typechecked).
    assert(lv.t->ref->lenstorage != IS_VARINT);
    auto f = RelValue(rhs);
    if (auto d = Is<Dot>(lval); d && d->IsField()) {
        auto ht = d->obj->exprtype;
        if (ht && ht->kind == TY_REF) ht = ht->ref->sub;
        if (ht && ht->kind == TY_STRUCT && IsFix(ht))
            f.apart = RelSlotApart(lv.t, ht, StructLayout(SI(ht)).offs[(size_t)d->fieldidx]);
    }
    EmitRelStoreAt(BytesAddrOf(lv), lv.t, rv, ln, true, f);
}

inline void CodeGen::GenRebind(Assign *a, Loc lv) {
    if (IsRelRef(lv.t)) {
        GenRelAssign(lv, a->lval, a->rhs, a->line);
        return;
    }
    assert(lv.val);
    if (Is<NullLit>(a->rhs)) {
        if (IsResz(lv.t->ref->sub)) L("GS_MEMZERO(&", lv.s, ", sizeof(", lv.s, "));");
        else L(lv.s, " = NULL;");
        return;
    }
    L(lv.s, " = ", lv.ispref ? GenPrefVal(a->rhs) : GenX(a->rhs), ";");
}

// ------------------------------------------------------------------
// Returns: normal, forwarding a multi-value call, exiting an inlined
// body, and long-distance (§7.9).

// A multi-value call whose results a return forwards (§7.1) into channels of
// the returned types `rets`: chans[i] is where result i goes -- the stack a
// bytes-class value is built on (a resizable one's count into its lenlv), or
// the lvalue a fixed one lands in, a temporary where it names none. A result
// the checker adapted to its return type (CheckReturn: an integer to a wider
// type or a float, a variant to its ADT, a reference to its pointee) arrives
// in the callee's type first and converts into its channel; a variant that
// is not fixed-size builds its variable-mode ADT in place instead, behind
// the tag (GenAdtAdapted). Returns each fixed result's C expression, which
// the caller stores.
inline vector<string> CodeGen::GenForward(Call *c, const vector<TypeExpr *> &rets,
                                          const vector<Dst> &chans) {
    vector<Dst> dsts;
    vector<Loc> arrived(rets.size());
    // A tag written ahead of the call sits in front of whatever an exit
    // taken in the call's arguments builds on its stack (ExitStart).
    deque<OpenAt> open;
    vector<string> words(rets.size());
    for (size_t i = 0; i < rets.size(); i++) {
        auto ct = c->rettypes[i];
        if (TEq(ct, rets[i])) {
            auto d = chans[i];
            if (d.k == DK_DISCARD) {
                d = Dst { DK_LVALUE, T() };
                FixedLocal(rets[i], d.s);
            }
            dsts.push_back(d);
            continue;
        }
        if (ct->kind == TY_VARIANT && IsBytesT(ct)) {
            open.emplace_back(*this, chans[i].s);
            dsts.push_back(VariantBehindTag(ct, rets[i], chans[i], words[i]));
            continue;
        }
        auto &lv = arrived[i];
        string stk;
        if (IsResz(ct)) {
            auto h = RzTemp(ct, stk);
            lv = RzTempLoc(ct, h, stk);
            dsts.push_back(Dst { DK_STACK, stk, ct, RzLenLv(ct, h) });
        } else if (IsBytesT(ct)) {
            lv.t = ct;
            lv.s = BytesTemp(stk);
            lv.stk = stk;
            dsts.push_back(Dst { DK_STACK, stk, ct });
        } else {
            lv.t = ct;
            lv.val = true;
            lv.s = T();
            FixedLocal(ct, lv.s);
            dsts.push_back(Dst { DK_LVALUE, lv.s, ct });
        }
    }
    auto res = EmitCall(c, dsts[0], &dsts);
    open.clear();
    for (size_t i = 0; i < rets.size(); i++) CloseVariant(words[i], chans[i].s);
    vector<string> vals(rets.size());
    for (size_t i = 0; i < rets.size(); i++) {
        auto rt = rets[i];
        auto r = i < res.size() ? res[i] : string();
        if (auto lv = arrived[i]; lv.t) {
            // Where the call left the value (its C result, say).
            if (!IsResz(lv.t) && !r.empty()) lv.s = r;
            if (IsBytesT(rt)) ConstructFromLoc(lv, rt, chans[i].s, chans[i].lenlv, c->line);
            else vals[i] = LoadLoc(lv, rt, c->line);
        } else if (!IsBytesT(rt)) {
            vals[i] = !r.empty() ? r : dsts[i].s;
        }
    }
    return vals;
}

inline void CodeGen::GenNormalReturn(const vector<Node *> &vals) {
    auto sp = curspec;
    assert(sp);
    auto &si = *curinfo;
    string retv;
    // A single call forwards all its return values (§7.1).
    if (vals.size() == 1 && sp->rets.size() > 1) {
        if (auto c = Is<Call>(vals[0]); c && c->rettypes.size() == sp->rets.size()) {
            vector<Dst> chans(sp->rets.size());
            vector<string> starts(sp->rets.size());
            for (size_t i = 0; i < sp->rets.size(); i++) {
                auto rt = sp->rets[i];
                auto dst = cat("gs_dst", i);
                if (IsResz(rt)) chans[i] = Dst { DK_STACK, dst, rt, cat("(*gs_rl", i, ")") };
                else if (IsBytesT(rt)) chans[i] = Dst { DK_STACK, dst };
                else if (NeedsResultLocation(rt))
                    chans[i] = Dst { DK_LVALUE, cat("(*gs_r", i, ")"), rt };
                else if (PtrAbi(rt)) chans[i] = FreshLv(cat("(*gs_r", i, ")"), rt);
                else continue;
                if (IsBytesT(rt)) starts[i] = ExitStart(c, dst, "", 0);
            }
            auto fixed = GenForward(c, sp->rets, chans);
            for (size_t i = 0; i < sp->rets.size(); i++) {
                if (IsBytesT(sp->rets[i])) continue;
                if ((int)i == si.cret) retv = fixed[i];
                else if (!NeedsResultLocation(sp->rets[i]) && fixed[i] != chans[i].s)
                    L("*gs_r", i, " = ", fixed[i], ";");
            }
            for (size_t i = 0; i < sp->rets.size(); i++)
                if (!starts[i].empty())
                    LandValue(cat("gs_dst", i), DstTop0(i), starts[i], sp->rets[i],
                              cat("(*gs_rl", i, ")"));
            Epilogue(retv);
            return;
        }
    }
    assert(vals.size() == sp->rets.size());
    for (size_t i = 0; i < vals.size(); i++) {
        auto rt = sp->rets[i];
        auto id = Is<Ident>(vals[i]);
        auto named = id && id->vdef ? nrvo.find(id->vdef) : nrvo.end();
        auto dst = cat("gs_dst", i);
        // Inline destinations belong to their own block; only DetectNrvo's
        // entries alias this function's return destinations.
        auto direct = named != nrvo.end() && !named->second.inlined && named->second.stk == dst;
        if (IsResz(rt) || (emiter && i == 0)) {
            if (direct) {
                // Built at the destination; only the count (or the frame
                // object) travels.
                AbandonElems(dst, 0);
                if (IsFrameObj(rt)) L("*gs_rl", i, " = ", HdrLv(id->vdef), ";");
                else L("*gs_rl", i, " = ", HdrLv(id->vdef), ".len;");
                continue;
            }
            NoSelfRelCopy(vals[i]);
            auto lenlv = cat("(*gs_rl", i, ")");
            auto start = ExitStart(vals[i], dst, lenlv, 0);
            GenConstruct(vals[i], dst, rt, lenlv);
            if (!start.empty()) LandValue(dst, DstTop0(i), start, rt, lenlv);
        } else if (IsBytesT(rt)) {
            if (direct) {
                // In place already. A resizable local's elements sit at
                // the destination behind the length prefix reserved for
                // them at its declaration; the count goes in there now.
                AbandonElems(dst, 0);
                if (IsResz(id->vdef->type)) EmitNrvoFinish(named->second);
                continue;
            }
            NoSelfRelCopy(vals[i]);
            auto start = ExitStart(vals[i], dst, "", 0);
            GenConstruct(vals[i], dst, rt);
            if (!start.empty()) LandValue(dst, DstTop0(i), start, rt, "");
        } else if (NeedsResultLocation(rt)) {
            GenAny(vals[i], Dst { DK_LVALUE, cat("(*gs_r", i, ")"), rt });
        } else if ((int)i == si.cret) {
            retv = T();
            L(CT(rt), " ", retv, ";");
            GenAny(vals[i], Dst { DK_LVALUE, retv, rt });
        } else if (PtrAbi(rt)) {
            // The caller points gs_r at fresh storage (Dst::fresh), so the
            // value is built there directly.
            GenAny(vals[i], FreshLv(cat("(*gs_r", i, ")"), rt));
        } else {
            auto tv = T();
            FixedLocal(rt, tv);
            GenAny(vals[i], Dst { DK_LVALUE, tv, rt });
            L("*gs_r", i, " = ", tv, ";");
        }
    }
    Epilogue(retv);
}

// Writes the count, and the bytes the elements take where arrays of type `a`
// store them, into the prefix bytes reserved at `pref`, in front of
// the `count` elements that run from `elems` to the top of `stk`. Fixed
// widths patch in place; a varint moves the elements up by one or two
// bytes only when the count outgrew its reserved byte.
inline void CodeGen::EmitPrefixPatch(const string &pref, TypeArray *a, const string &stk,
                                     const string &count, const string &elems) {
    auto ls = LenStore(a);
    string bytes;
    if (BytesWord(a)) {
        bytes = T();
        L("int64_t ", bytes, " = ", Top(stk), " - (", elems, ");");
    }
    if (ls != IS_VARINT) {
        EmitLenCheck(ls, count);
        L("*(", IntCT(ls), " *)", pref, " = (", IntCT(ls), ")(", count, ");");
        if (!bytes.empty()) EmitBytesStore(BytesStore(a), cat(pref, " + ", IntSize(ls)), bytes);
        return;
    }
    L("if ((", count, ") < 128) {");
    ind++;
    L("*", pref, " = (uint8_t)(", count, ");");
    ind--;
    L("} else {");
    ind++;
    auto tmp = T(), ms = T();
    L("uint8_t ", tmp, "[10];");
    L("int64_t ", ms, " = gs_uleb_write(", tmp, ", (uint64_t)(", count, "));");
    L("memmove((", elems, ") + ", ms, " - 1, ", elems, ", (size_t)(", Top(stk), " - (",
      elems, ")));");
    L("GS_MEMCPY(", pref, ", ", tmp, ", (size_t)", ms, ");");
    L(TopW(stk), " += ", ms, " - 1;");
    ind--;
    L("}");
    if (!bytes.empty())
        EmitBytesStore(BytesStore(a), cat(pref, " + GS_ULEB_SIZE(", pref, ")"), bytes);
}

// Completes a named result whose elements are already at the destination:
// the count goes to the receiving header, or into the prefix reserved in
// front of the elements when the destination is a value slot.
inline void CodeGen::EmitNrvoFinish(const NrvoDest &nd) {
    if (nd.hdr.empty()) return;   // A packed non-resizable result is complete.
    if (nd.fo) { L(nd.lenlv, " = ", nd.hdr, ";"); return; }
    if (!nd.prefix) { L(nd.lenlv, " = ", nd.hdr, ".len;"); return; }
    EmitPrefixPatch(nd.pref, nd.at, nd.stk, cat(nd.hdr, ".len"), cat(nd.hdr, ".base"));
}

inline void CodeGen::Epilogue(const string &retv) {
    EmitExitRestores(0);
    MarkStore();   // The caller and every later callee read stack tops from memory.
    for (auto &s : fdstsaves) L(s);
    L(retv.empty() ? "return;" : cat("return ", retv, ";"));
    termjump = true;
}

// The dummy C return value used on propagate paths. `rfval` names the
// target to propagate to, or is empty when gs_rf already holds it (an
// intermediate frame passing on a propagation it did not start).
inline void CodeGen::PropagateReturn(const string &rfval) {
    propagating = true;
    EmitExitRestores(0);
    propagating = false;
    MarkStore();
    for (auto &s : fdstsaves) L(s);
    if (!rfval.empty()) L("gs_rf = ", rfval, ";");
    if (curinfo->cret >= 0) {
        auto d = T();
        L(CT(curspec->rets[curinfo->cret]), " ", d, " = {0};");
        L("return ", d, ";");
    } else {
        L("return;");
    }
    termjump = true;
}

// Long-distance return site: values into the target's channels, then
// propagate the discriminant.
inline void CodeGen::GenFromReturn(Return *r) {
    auto t = r->targetspec;
    assert(t);
    auto tid = fromids[t];
    EnsureFromChannels(t);
    auto &rets = t->rets;
    assert(r->vals.size() == rets.size() ||
           (r->vals.size() == 1 && Is<Call>(r->vals[0])));
    // A channel may be on the stack of any construction this leaves.
    for (auto id : loopstack)
        if (!loopcons[id].empty() && loopcons[id] != BLOCKREGION &&
            loopcons[id].compare(0, 3, "GS(") != 0) uncachedcons.insert(id);
    // The values land at the channels' tops, which is not where the target's
    // caller expects them when anything was built in its destination since:
    // the catch moves them down from here (EmitRfCheck).
    // In a cycle, a call among the values may end in a return to another
    // activation of the target, over the same channels: they are given what
    // this one hands back only once all of it is there.
    vector<pair<string, string>> late;
    auto channel = [&](const string &chan, const string &ct) {
        if (!t->incycle) return chan;
        auto v = T();
        L(ct, " ", v, ";");
        late.push_back({ chan, v });
        return v;
    };
    for (size_t i = 0; i < rets.size(); i++)
        if (IsBytesT(rets[i]))
            L(channel(cat("gs_fval_", tid, "_", i), "uint8_t *"), " = ",
              Top(cat("gs_fdst_", tid, "_", i)), ";");
    vector<string> lrets(rets.size());
    for (size_t i = 0; i < rets.size(); i++) {
        auto lret = cat("gs_lret_", tid, "_", i);
        if (NeedsResultLocation(rets[i])) lrets[i] = cat("(*", lret, ")");
        else if (IsResz(rets[i]) && !IsFrameObj(rets[i])) lrets[i] = channel(lret, "int64_t");
        else if (IsResz(rets[i]) || IsFix(rets[i])) lrets[i] = channel(lret, CT(rets[i]));
    }
    if (r->vals.size() == rets.size()) {
        for (size_t i = 0; i < rets.size(); i++) {
            if (IsBytesT(rets[i]))
                GenConstruct(r->vals[i], cat("gs_fdst_", tid, "_", i), rets[i], lrets[i]);
            else
                GenAny(r->vals[i], Dst { DK_LVALUE, lrets[i], rets[i] });
        }
    } else {
        // Forward one call's values into the channels.
        vector<Dst> chans;
        for (size_t i = 0; i < rets.size(); i++) {
            auto stk = cat("gs_fdst_", tid, "_", i);
            if (IsResz(rets[i])) chans.push_back(Dst { DK_STACK, stk, rets[i], lrets[i] });
            else if (IsBytesT(rets[i])) chans.push_back(Dst { DK_STACK, stk });
            else chans.push_back(Dst { DK_LVALUE, lrets[i], rets[i] });
        }
        auto fixed = GenForward(Is<Call>(r->vals[0]), rets, chans);
        for (size_t i = 0; i < rets.size(); i++)
            if (!fixed[i].empty() && fixed[i] != chans[i].s) L(chans[i].s, " = ", fixed[i], ";");
    }
    for (auto &[chan, v] : late) L(chan, " = ", v, ";");
    assert(curinfo && curinfo->hasrf);
    PropagateReturn(cat(tid));
}

inline void CodeGen::EnsureFromChannels(FnSpec *t) {
    if (fromemitted.count(t)) return;
    fromemitted.insert(t);
    data += FromChannels(t, cat(fromids[t]));
}

// The declarations of target t's channels, its number spelled tid.
inline string CodeGen::FromChannels(FnSpec *t, const string &tid) {
    string decls;
    auto &rets = t->rets;
    for (size_t i = 0; i < rets.size(); i++) {
        if (IsFix(rets[i])) {
            Append(decls, DataLinkage(), "GS_TLS ", CT(rets[i]), NeedsResultLocation(rets[i]) ? " *" : " ",
                   "gs_lret_", tid, "_", i, ";\n");
            continue;
        }
        Append(decls, DataLinkage(), "GS_TLS gs_stack *gs_fdst_", tid, "_", i, ";\n");
        Append(decls, DataLinkage(), "GS_TLS uint8_t *gs_fval_", tid, "_", i, ";\n");
        if (IsResz(rets[i]))
            Append(decls, DataLinkage(), "GS_TLS ", IsFrameObj(rets[i]) ? CT(rets[i]) : string("int64_t"),
                   " gs_lret_", tid, "_", i, ";\n");
    }
    return decls;
}

// ------------------------------------------------------------------
// A call's first result as its receiver takes it (the calls themselves are
// in codegen_calls.h).

// The first return value adjusted to the context it is received in: a
// reference received in a value context loads the pointee, and an array
// of another kind constructs the static-capacity limited array or slice
// expected. `want` is the receiver's type where it knows it; the call's
// checked type otherwise.
inline string CodeGen::CallVal0(Call *c, const string &r0, TypeExpr *want) {
    auto rt = c->rettypes.empty() ? nullptr : c->rettypes[0];
    auto et = want ? want : c->exprtype;
    // copy(x) yields its value in the context's representation already.
    if (c->builtin == B_COPY) return r0;
    if (rt && et && IsStaticLimited(et)) {
        auto st = IsPlainRef(rt) ? rt->ref->sub : rt;
        if ((st->kind == TY_ARRAY || st->kind == TY_SLICE) && !TEq(st, et))
            return AdaptToFixed(CallResLoc(c, r0), et, c->line);
    }
    auto st = rt && IsPlainRef(rt) ? rt->ref->sub : rt;
    if (st && st->kind == TY_ARRAY && et && et->kind == TY_SLICE) {
        // An array result, or the array a reference result points at, passed
        // where a slice is expected (§3.10): sliced whole where it lies. A
        // result lives to the end of the statement like any temporary; one
        // that arrives as a C value is held in a named temp for the slice to
        // point into.
        auto lv = CallResLoc(c, r0);
        if (lv.val && st == rt) {
            auto tv = T();
            FixedLocal(rt, tv, r0);
            lv.s = tv;
        }
        return LoadLoc(lv, et, c->line);
    }
    if (rt && rt->kind == TY_REF && rt->ref->lenstorage < 0 && et &&
        et->kind != TY_REF && et->kind != TY_VOID) {
        if (IsVarintT(rt->ref->sub)) return cat("gs_zig_read(", r0, ")");
        if (IsResz(rt->ref->sub) || IsBytesT(rt->ref->sub)) return r0;
        return PointeeLv(r0, rt->ref->sub);
    }
    return r0;
}

// The first return value as a location, in the representation its return
// type arrives in: a header for a resizable, a base pointer for another
// bytes-class value, a C value otherwise; a reference is its pointee.
inline CodeGen::Loc CodeGen::CallResLoc(Call *c, const string &r0) {
    auto rt = c->rettypes[0];
    Loc lv;
    if (IsPlainRef(rt)) {
        auto sub = rt->ref->sub;
        if (IsResz(sub)) return FatRefLoc(r0, sub);
        if (IsBytesT(sub)) return BytesLoc(r0, sub, Loc {});
        lv.t = sub;
        lv.val = true;
        lv.s = PointeeLv(r0, sub);
        return lv;
    }
    if (IsResz(rt)) return RzTempLoc(rt, r0, "");
    if (IsBytesT(rt)) return BytesLoc(r0, rt, Loc {});
    lv.t = rt;
    lv.val = true;
    lv.s = r0;
    return lv;
}

}  // namespace goose
