// Goose compiler — a `simd for` body lowered to lanes and masks (§11.3,
// docs/design/child_threads.md 4.11). The C compiler vectorizes a marked
// loop under its independence pragma only where the body is straight-line
// code. Here the compiler makes the lanes itself: the loop runs GS_VW(U)
// consecutive iterations at once over the lane layer of runtime.h, every
// value that differs between them a vector and every branch on one a mask,
// and the scalar loop runs the iterations a whole vector does not cover.
//
// Two passes over the body, as the optimizer and BCE left it. Classify
// finds the shape of every value (uniform, linear, varying) and which
// constructs take lanes out of a mask, as a least fixed point, and either
// admits the loop or names what it does not lower, emitting nothing. Emit
// then writes the vector loop. A subtree that is uniform throughout goes
// through the scalar emitter unchanged (cg.GenStmt, cg.GenVal).
//
// Masks. A statement runs under a mask, the lanes for which the scalar loop
// would be running it; "" is every lane. A mask is a C variable that is
// never changed while statements run under its name: a statement that can
// take lanes away (a break, continue or return under a varying condition)
// is followed by a new mask, and a loop's own mask changes only between
// its iterations. So an assignment under the mask its variable was
// declared under is a plain one, and under any other a blend.
#pragma once

namespace goose {

struct Spmd {
    CodeGen &cg;
    ForLoop *loop;
    Spmd(CodeGen &_cg, ForLoop *_loop) : cg(_cg), loop(_loop) {}

    enum Shape : uint8_t { SU, SL, SV };

    // ------------------------------------------------------------------
    // Types a lane can hold: the numbers and bool.

    static bool IsInt(const TypeExpr *t) {
        return t && t->kind == TY_INT && t->intstorage != IS_VARINT;
    }
    static bool IsNum(const TypeExpr *t) { return IsInt(t) || (t && t->kind == TY_FLT); }
    static bool IsBoolT(const TypeExpr *t) { return t && t->kind == TY_BOOL; }
    static bool IsLane(const TypeExpr *t) { return IsNum(t) || IsBoolT(t); }
    static int Bits(const TypeExpr *t) {
        if (t->kind == TY_FLT) return t->fltstorage == FS_F32 ? 32 : 64;
        return IntBits(t->intstorage);
    }
    static bool SameT(const TypeExpr *a, const TypeExpr *b) {
        if (a->kind != b->kind) return false;
        if (a->kind == TY_INT) return a->intstorage == b->intstorage;
        if (a->kind == TY_FLT) return a->fltstorage == b->fltstorage;
        return a->kind == TY_BOOL;
    }
    // The lane layer's name of a number type.
    static string TN(const TypeExpr *t) {
        if (t->kind == TY_FLT) return t->fltstorage == FS_F32 ? "f32" : "f64";
        return IntStorageName(t->intstorage);
    }
    // What an array's bools are in memory.
    TypeExpr *MemT(TypeExpr *t) { return IsBoolT(t) ? cg.ast.inttypes[IS_U8] : t; }

    // ------------------------------------------------------------------
    // Classification.

    struct Var {
        Shape shape = SU;
        int declmask = -1;      // The mask its declaration runs under.
        int64_t stride = 1;     // SL: the step from lane to lane.
        bool body = false;      // Declared by the body, or bound by a loop in it.
    };
    unordered_map<const VarDef *, Var> vars;
    unordered_map<const Node *, Shape> eshape;
    // Loops, the marked one included, whose lanes leave one by one: a varying
    // condition or bound, or a break or continue under one.
    set<const Node *> masked;
    // Loops every lane runs alike, out of which a return in the body takes lanes.
    set<const Node *> carried;
    set<const Node *> brkto, cntto;   // Masked loops a break, a continue leaves.
    set<const Node *> retto;          // Inlined bodies a return leaves.
    // Per statement: the constructs around it whose lanes it can take away.
    unordered_map<const Node *, vector<const Node *>> diverts;
    bool changed = false;
    string why;
    Line whyline;
    int nmask = 0, curmask = 0;
    int minbits = 64, maxbits = 0;
    int unit = 0;

    // A marked loop over a sequence: its elements and their count, which the
    // caller read before the loop, and the binder where it is a reference to
    // the iteration's element.
    string seqp, seqn;
    TypeExpr *seqelem = nullptr;
    const VarDef *elemref = nullptr;

    struct CCtl {
        const Node *node;
        int bodymask;
        SFunction *sf;
        bool isloop;
    };
    vector<CCtl> cctl;
    set<const Node *> pend;

    void Decline(const Node *n, const string &what) {
        if (!why.empty()) return;
        why = what;
        whyline = n->line;
    }
    void Raise(const VarDef *vd, Shape s) {
        auto &v = vars[vd];
        if (s > v.shape) {
            v.shape = s;
            changed = true;
        }
    }
    void Count(const TypeExpr *t) {
        if (!IsNum(t)) return;
        minbits = std::min(minbits, Bits(t));
        maxbits = std::max(maxbits, Bits(t));
    }
    template<typename S> void Mark(S &s, const Node *n) {
        if (s.insert(n).second) changed = true;
    }

    static bool IsLoop(const Node *n) {
        return n->nkind == NK_While || n->nkind == NK_ForLoop || n->nkind == NK_LoopExpr;
    }
    static const VarDef *RootVar(Node *n) {
        while (n) {
            if (auto id = Is<Ident>(n)) return id->vdef;
            if (auto d = Is<Dot>(n)) n = d->obj;
            else if (auto ix = Is<Index>(n)) n = ix->obj;
            else if (auto sl = Is<SliceExpr>(n)) n = sl->obj;
            else if (auto u = Is<Unary>(n)) n = u->child;
            else return nullptr;
        }
        return nullptr;
    }
    // A variable, or a field of one: a place whose address takes no check
    // and runs nothing.
    static bool PlainPath(Node *n) {
        if (auto id = Is<Ident>(n)) return id->vdef != nullptr;
        if (auto d = Is<Dot>(n)) return d->IsField() && PlainPath(d->obj);
        return false;
    }

    // Whether everything in n is the same in every lane and no jump leaves
    // it: the scalar emitter then writes it as it writes it anywhere.
    bool UniTree(Node *n, vector<const Node *> &in) {
        if (!n) return true;
        switch (n->nkind) {
            case NK_Ident: {
                auto id = static_cast<Ident *>(n);
                if (!id->vdef) return true;
                auto it = vars.find(id->vdef);
                return it == vars.end() || it->second.shape == SU;
            }
            case NK_VarDecl:
                for (auto d : static_cast<VarDecl *>(n)->defs) {
                    auto it = vars.find(d);
                    if (it != vars.end() && it->second.shape != SU) return false;
                }
                break;
            case NK_Break: {
                auto found = false;
                for (auto c : in) found = found || IsLoop(c) || c->nkind == NK_EarlyBlock;
                if (!found) return false;
                break;
            }
            case NK_Continue: {
                auto found = false;
                for (auto c : in) found = found || IsLoop(c);
                if (!found) return false;
                break;
            }
            case NK_Return: {
                auto r = static_cast<Return *>(n);
                auto found = false;
                for (auto c : in)
                    if (auto ib = Is<InlineBlock>(c)) found = found || ib->sf == r->target;
                if (!found) return false;
                break;
            }
            case NK_FnDecl: return true;
            default: break;
        }
        auto scope = IsLoop(n) || n->nkind == NK_EarlyBlock || n->nkind == NK_InlineBlock;
        if (scope) in.push_back(n);
        auto ok = true;
        RunChildren(n, [&](Node *ch) { ok = ok && UniTree(ch, in); });
        if (scope) in.pop_back();
        return ok;
    }
    bool UniTree(Node *n) {
        vector<const Node *> in;
        return UniTree(n, in);
    }

    // Whether n is a value that can be computed whatever the mask: it runs
    // nothing but arithmetic, so it can neither abort, loop nor write.
    bool Spec(Node *n) {
        if (!n) return true;
        switch (n->nkind) {
            case NK_IntLit: case NK_FltLit: case NK_BoolLit: case NK_Ident: return true;
            case NK_Unary: {
                auto u = static_cast<Unary *>(n);
                return u->op != T_BITAND && Spec(u->child);
            }
            case NK_Binary: {
                auto b = static_cast<Binary *>(n);
                if (b->op == T_DOTEQ || b->op == T_DOTNEQ) return false;
                if (b->op == T_DIV || b->op == T_MOD) {
                    auto lt = cg.OperandT(b->left->exprtype);
                    if (!lt || lt->kind == TY_FLT ? b->op == T_MOD : !SafeDivisor(b)) return false;
                }
                return Spec(b->left) && Spec(b->right);
            }
            case NK_AsCast: {
                auto c = static_cast<AsCast *>(n);
                return !(c->totype && c->totype->ix && !c->nobc) && Spec(c->child);
            }
            case NK_Dot: {
                auto d = static_cast<Dot *>(n);
                return (d->IsField() || d->member >= 0) && PlainPath(d->obj);
            }
            case NK_IfExpr: {
                auto f = static_cast<IfExpr *>(n);
                return f->elseb && Spec(f->cond) && SpecBlock(f->thenb) && Spec(f->elseb);
            }
            case NK_Block: return SpecBlock(static_cast<Block *>(n));
            case NK_InlineBlock: return SpecBlock(static_cast<InlineBlock *>(n)->body);
            default: return false;
        }
    }
    // An integer division that needs no test: BCE found its operands
    // positive, or it divides by a constant that is neither 0 nor -1.
    static bool SafeLit(Node *divisor) {
        auto lit = Is<IntLit>(divisor);
        return lit && lit->val != 0 && (lit->uns || lit->val != -1);
    }
    static bool SafeDivisor(Binary *b) { return b->nonneg || SafeLit(b->right); }
    bool SpecDecl(Node *s) {
        auto vd = Is<VarDecl>(s);
        if (!vd || vd->byref || vd->defs.size() != 1 || vd->inits.size() > 1) return false;
        return vd->inits.empty() || Spec(vd->inits[0]);
    }
    // Declarations of such values and a value: an inlined min or abs.
    bool SpecBlock(Block *b) {
        for (auto s : b->stmts)
            if (!SpecDecl(s)) return false;
        return b->tail && Spec(b->tail);
    }

    // A uniform subtree: the declarations in it run under the current mask,
    // and a body local it writes that was declared under another is no
    // longer the same in every lane.
    void NoteUni(Node *n) {
        function<void(Node *)> walk = [&](Node *m) {
            if (!m) return;
            if (auto vd = Is<VarDecl>(m))
                for (auto d : vd->defs) {
                    auto &v = vars[d];
                    v.declmask = curmask;
                    v.body = true;
                }
            if (auto fl = Is<ForLoop>(m))
                for (auto d : { fl->vdef, fl->idxdef })
                    if (d) {
                        auto &v = vars[d];
                        v.declmask = curmask;
                        v.body = true;
                    }
            Node *target = nullptr;
            if (auto a = Is<Assign>(m)) target = a->lval;
            else if (auto i = Is<IncDec>(m)) target = i->lval;
            else if (auto u = Is<Unary>(m); u && u->op == T_BITAND) target = u->child;
            if (target)
                if (auto vd = RootVar(target)) {
                    auto it = vars.find(vd);
                    if (it != vars.end() && it->second.body && it->second.declmask != curmask)
                        Raise(vd, SV);
                }
            RunChildren(m, walk);
        };
        walk(n);
    }

    // A value a lane holds: a number or a bool, and no reference to one.
    void NeedLane(Node *n) {
        auto t = n->exprtype;
        if (!t || t->kind == TY_REF || !IsLane(t))
            Decline(n, "a value that is neither a number nor a bool and differs between iterations");
    }
    Shape CV(Node *n) {
        auto s = C(n);
        if (s != SU || !UniTree(n)) NeedLane(n);
        return s;
    }

    Shape C(Node *n) {
        if (!n) return SU;
        auto s = C1(n);
        eshape[n] = s;
        return s;
    }

    Shape C1(Node *n) {
        // The statements the mask rules read, uniform or not.
        switch (n->nkind) {
            case NK_VarDecl: return CVarDecl(static_cast<VarDecl *>(n));
            case NK_Assign: return CAssign(static_cast<Assign *>(n));
            case NK_IncDec: return CIncDec(static_cast<IncDec *>(n));
            default: break;
        }
        if (UniTree(n)) {
            NoteUni(n);
            return SU;
        }
        switch (n->nkind) {
            case NK_Ident: {
                auto id = static_cast<Ident *>(n);
                auto &v = vars[id->vdef];
                if (v.shape == SV) Count(id->vdef->type);
                return v.shape;
            }
            case NK_Unary: {
                auto u = static_cast<Unary *>(n);
                if (u->op == T_BITAND) {
                    Decline(n, "a reference to a value that differs between iterations");
                    return SV;
                }
                CV(u->child);
                auto ot = cg.OperandT(u->child->exprtype);
                if (u->op == T_NOT ? !IsBoolT(ot) : u->op == T_BITNOT ? !IsInt(ot) : !IsNum(ot))
                    Decline(n, "an operation on a value that is no number");
                Count(ot);
                return SV;
            }
            case NK_Binary: return CBinary(static_cast<Binary *>(n));
            case NK_AsCast: return CCast(static_cast<AsCast *>(n));
            case NK_Index: return CIndex(static_cast<Index *>(n));
            case NK_Dot:
                Decline(n, "a field of a value that differs between iterations");
                return SV;
            case NK_IfExpr: return CIf(static_cast<IfExpr *>(n));
            case NK_Block: return CBlock(static_cast<Block *>(n));
            case NK_InlineBlock: return CInline(static_cast<InlineBlock *>(n));
            case NK_While: case NK_ForLoop: case NK_LoopExpr: return CLoop(n);
            case NK_Break: case NK_Continue: return CJump(n);
            case NK_Return: return CReturn(static_cast<Return *>(n));
            case NK_Call: return CCall(static_cast<Call *>(n));
            case NK_SliceExpr:
                Decline(n, "a slice that differs between iterations");
                return SV;
            case NK_StructLit: case NK_ArrayLit:
                Decline(n, "a struct or array value that differs between iterations");
                return SV;
            case NK_MatchExpr:
                Decline(n, "a match over values that differ between iterations");
                return SV;
            case NK_EarlyBlock:
                Decline(n, "a `block` whose statements differ between iterations");
                return SV;
            case NK_Defer:
                Decline(n, "a defer in the body");
                return SV;
            default:
                Decline(n, "a construct the lane lowering does not cover");
                return SV;
        }
    }

    Shape CBinary(Binary *b) {
        auto op = b->op;
        if (op == T_ANDAND || op == T_OROR) {
            auto ls = CV(b->left);
            // A right operand that can abort or run a loop runs under the
            // lanes the left one sends on.
            auto m0 = curmask;
            if (ls != SU && !Spec(b->right)) curmask = ++nmask;
            CV(b->right);
            curmask = m0;
            return SV;
        }
        if (op == T_DOTEQ || op == T_DOTNEQ) {
            Decline(b, "a comparison of references that differ between iterations");
            return SV;
        }
        auto lt = cg.OperandT(b->left->exprtype);
        auto ls = CV(b->left), rs = CV(b->right);
        auto cmp = op == T_LT || op == T_GT || op == T_LTEQ || op == T_GTEQ || op == T_EQ ||
                   op == T_NEQ;
        if (!IsLane(lt) || (IsBoolT(lt) && op != T_EQ && op != T_NEQ)) {
            Decline(b, "an operation on values that are no numbers");
            return SV;
        }
        if (cmp) {
            Count(lt);
            return SV;
        }
        // i + u and u + i at 64 bits stay linear: lane l is lane 0's plus l.
        if (IsInt(lt) && Bits(lt) == 64) {
            if ((op == T_PLUS || op == T_MINUS) && ls == SL && rs == SU && Spec(b->right)) return SL;
            if (op == T_PLUS && ls == SU && rs == SL && Spec(b->left)) return SL;
        }
        Count(lt);
        return SV;
    }

    Shape CCast(AsCast *c) {
        auto s = CV(c->child);
        auto st = cg.OperandT(c->child->exprtype), tt = c->totype;
        if (!IsNum(st) || !IsNum(tt)) {
            Decline(c, "a conversion of values that are no numbers");
            return SV;
        }
        if (tt->ix && !c->nobc) {
            Decline(c, "a checked conversion to an index type of values that differ between iterations");
            return SV;
        }
        // Widened to 64 bits a linear value is linear still: no lane of it
        // wraps at the narrower type (the loop's own variable never does).
        if (s == SL && IsInt(st) && IsInt(tt) && Bits(tt) == 64) return SL;
        Count(tt);
        return SV;
    }

    // The element type of the array or slice ix indexes, null where it is
    // neither or the path to it is more than a variable and its fields.
    TypeExpr *ElemOf(Index *ix) {
        if (!PlainPath(ix->obj)) return nullptr;
        auto ot = cg.OperandT(ix->obj->exprtype);
        if (!ot) return nullptr;
        if (ot->kind == TY_SLICE) return ot->sub;
        if (ot->kind == TY_ARRAY) return ot->arr->sub;
        return nullptr;
    }

    // An element read or written at the loop's own index, or that plus a
    // uniform: GS_VW consecutive elements.
    bool CPlace(Index *ix) {
        auto elem = ElemOf(ix);
        if (!UniTree(ix->obj) || !elem) {
            Decline(ix, "an element of an array the body computes");
            return false;
        }
        if (!IsLane(elem) || !cg.IsFix(elem)) {
            Decline(ix, "an array whose elements are neither numbers nor bools, at an index that "
                        "differs between iterations");
            return false;
        }
        auto is = CV(ix->idx);
        auto it = cg.OperandT(ix->idx->exprtype);
        if (is != SL || !IsInt(it) || Stride(ix->idx) != 1) {
            Decline(ix, "an element at an index that is not the loop's own plus a constant (a gather)");
            return false;
        }
        Count(elem);   // A bool is a mask whatever the unit: it does not narrow it.
        return true;
    }
    Shape CIndex(Index *ix) {
        CPlace(ix);
        return SV;
    }

    // The step between lanes of a linear expression.
    int64_t Stride(Node *n) {
        if (auto id = Is<Ident>(n)) {
            auto it = vars.find(id->vdef);
            return it == vars.end() ? 0 : it->second.stride;
        }
        if (auto c = Is<AsCast>(n)) return Stride(c->child);
        if (auto b = Is<Binary>(n)) {
            auto ls = eshape.count(b->left) ? eshape[b->left] : SU;
            return Stride(ls == SL ? b->left : b->right);
        }
        return 0;
    }

    Shape CVarDecl(VarDecl *vd) {
        if (vd->defs.size() != 1 || vd->inits.size() > 1 || vd->byref) {
            if (UniTree(vd)) {
                NoteUni(vd);
                return SU;
            }
            Decline(vd, "a declaration of several values, or of a reference, that differ between "
                        "iterations");
            return SU;
        }
        auto d = vd->defs[0];
        auto init = vd->inits.empty() ? nullptr : vd->inits[0];
        {
            auto &v = vars[d];
            v.declmask = curmask;
            v.body = true;
        }
        auto s = SU;
        if (init) {
            s = C(init);
            // A uniform value of statements that are not: it has no scalar form.
            if (s == SU && !UniTree(init)) s = SV;
            // Under a mask a value that can abort runs for the lanes on only,
            // so it is theirs.
            if (s == SU && curmask != 0 && !Spec(init)) s = SV;
            if (s == SL && (d->isvar || !IsInt(d->type) ||
                            !SameT(d->type, cg.OperandT(init->exprtype))))
                s = SV;
        }
        if (s != SU) {
            if (!IsLane(d->type)) {
                Decline(vd, cat("`", d->name, "`, which is neither a number nor a bool and differs "
                                "between iterations"));
                return SU;
            }
            if (init) NeedLane(init);
            if (s == SL) vars[d].stride = Stride(init);
        }
        Raise(d, s);
        if (vars[d].shape == SV) Count(d->type);
        return SU;
    }

    // An assignment to a local of the body: a uniform stays one only where
    // it is assigned a uniform value under the mask it was declared under.
    void CVarWrite(Node *at, const VarDef *vd, Shape rs, bool unirhs) {
        auto it = vars.find(vd);
        if (it == vars.end() || !it->second.body) {
            Decline(at, cat("an assignment to `", vd->name, "`, a variable of the enclosing function"));
            return;
        }
        auto s = rs;
        if (s == SU && !unirhs) s = SV;
        if (s == SL) s = SV;
        if (it->second.declmask != curmask) s = SV;
        if (s != SV && it->second.shape == SU) return;
        if (!IsLane(vd->type)) {
            Decline(at, cat("`", vd->name, "`, which is neither a number nor a bool and differs "
                            "between iterations"));
            return;
        }
        Raise(vd, SV);
        Count(vd->type);
    }
    bool CompoundOk(Node *at, TType op, TypeExpr *t) {
        if (op == T_ASSIGN) return true;
        if (!IsNum(t)) {
            Decline(at, "a compound assignment to a value that is no number");
            return false;
        }
        return true;
    }

    Shape CAssign(Assign *a) {
        auto id = Is<Ident>(a->lval);
        if (a->op != T_DOTASSIGN && id && id->vdef && id->vdef == elemref) {
            // A write of the iteration's own element through the loop's `&x`.
            CV(a->rhs);
            CompoundOk(a, a->op, seqelem);
            return SU;
        }
        if (a->op != T_DOTASSIGN && id && id->vdef && !a->pointee) {
            auto rs = C(a->rhs);
            auto uni = UniTree(a->rhs);
            if (rs != SU || !uni) NeedLane(a->rhs);
            CVarWrite(a, id->vdef, rs, uni);
            if (vars.count(id->vdef) && vars[id->vdef].shape != SU) CompoundOk(a, a->op, id->vdef->type);
            return SU;
        }
        if (UniTree(a)) {
            NoteUni(a);
            return SU;
        }
        auto ix = Is<Index>(a->lval);
        if (a->op != T_DOTASSIGN && ix && !a->pointee) {
            if (!CPlace(ix)) return SU;
            CV(a->rhs);
            CompoundOk(a, a->op, ElemOf(ix));
            return SU;
        }
        Decline(a, "an assignment to a field, or through a reference, of a value that differs "
                   "between iterations");
        return SU;
    }

    Shape CIncDec(IncDec *i) {
        auto id = Is<Ident>(i->lval);
        if (id && id->vdef && id->vdef == elemref) {
            if (!IsNum(seqelem)) Decline(i, "an increment of a value that is no number");
            return SU;
        }
        if (id && id->vdef) {
            CVarWrite(i, id->vdef, SU, true);
            return SU;
        }
        if (UniTree(i)) {
            NoteUni(i);
            return SU;
        }
        if (auto ix = Is<Index>(i->lval)) {
            if (CPlace(ix) && !IsNum(ElemOf(ix))) Decline(i, "an increment of a value that is no number");
            return SU;
        }
        Decline(i, "an increment of a field of a value that differs between iterations");
        return SU;
    }

    Shape CIf(IfExpr *f) {
        auto cs = CV(f->cond);
        if (!IsBoolT(f->cond->exprtype)) Decline(f, "a condition that is no bool around values "
                                                    "that differ between iterations");
        auto mk = cs != SU;
        auto m0 = curmask;
        if (mk) curmask = ++nmask;
        C(f->thenb);
        curmask = mk ? ++nmask : m0;
        if (f->elseb) C(f->elseb);
        curmask = m0;
        return SV;
    }

    // A statement of a block: what it diverts, and a new mask after it
    // where it diverts anything.
    void CStmt(Node *s) {
        set<const Node *> outer;
        outer.swap(pend);
        C(s);
        diverts[s].assign(pend.begin(), pend.end());
        if (!pend.empty()) curmask = ++nmask;
        pend.insert(outer.begin(), outer.end());
    }
    Shape CBlock(Block *b) {
        for (auto s : b->stmts) CStmt(s);
        if (!b->tail) return SU;
        if (cg.IsVoidT(b->tail->exprtype)) {
            CStmt(b->tail);
            return SU;
        }
        return C(b->tail);
    }

    Shape CInline(InlineBlock *ib) {
        auto m0 = curmask;
        cctl.push_back({ ib, curmask, ib->sf, false });
        CBlock(ib->body);
        cctl.pop_back();
        curmask = m0;
        pend.erase(ib);
        return SV;
    }

    Shape CLoop(Node *n) {
        auto w = Is<While>(n);
        auto fl = Is<ForLoop>(n);
        auto lp = Is<LoopExpr>(n);
        auto m0 = curmask;
        auto los = SU;
        if (fl) {
            // A fork, and a float reduction's blocks and lanes (§11.3),
            // are outlined bodies with an order of their own.
            if ((fl->par & PF_PAR) || CodeGen::BlockedLoop(fl) || fl->parspec) {
                Decline(n, "a par for, or a loop with a float reduction, in the body");
                return SU;
            }
            if ((fl->iterkind != IK_RANGE && fl->iterkind != IK_COUNT) || fl->idxdef || fl->suspends) {
                Decline(n, "a loop over a sequence, or with an index binder, whose body differs "
                           "between iterations");
                return SU;
            }
            auto r = Is<RangeExpr>(fl->iter);
            auto ct = r ? r->exprtype : fl->iter->exprtype;
            if (!IsInt(ct) || !SameT(ct, fl->vdef->type) || fl->vdef->refwrite) {
                Decline(n, "a counted loop whose binder has a type of its own");
                return SU;
            }
            if (r) los = CV(r->lo);
            auto his = CV(r ? r->hi : fl->iter);
            if (los != SU || his != SU) Mark(masked, n);
        }
        if (lp)
            for (auto b : lp->breaks)
                if (b->val) {
                    Decline(n, "a loop with a value whose body differs between iterations");
                    return SU;
                }
        auto bm = masked.count(n) || carried.count(n) ? ++nmask : m0;
        cctl.push_back({ n, bm, nullptr, true });
        curmask = bm;
        if (fl) {
            auto &v = vars[fl->vdef];
            v.declmask = bm;
            v.body = true;
            if (los != SU) {
                Raise(fl->vdef, SV);
                Count(fl->vdef->type);
            }
        }
        if (w && CV(w->cond) != SU) Mark(masked, n);
        if (w && !IsBoolT(w->cond->exprtype)) Decline(n, "a condition that is no bool around values "
                                                         "that differ between iterations");
        CBlock(w ? w->body : fl ? fl->body : lp->body);
        cctl.pop_back();
        curmask = m0;
        pend.erase(n);
        // What is left passes through to a construct around the loop.
        if (!pend.empty() && !masked.count(n)) Mark(carried, n);
        return SU;
    }

    Shape CJump(Node *n) {
        auto isbreak = n->nkind == NK_Break;
        if (isbreak && static_cast<Break *>(n)->val) {
            Decline(n, "a break with a value");
            return SU;
        }
        const CCtl *t = nullptr;
        for (auto i = (int)cctl.size() - 1; i >= 0 && !t; i--)
            if (cctl[i].isloop) t = &cctl[i];
        if (!t || (isbreak && t->node == loop)) {
            Decline(n, "a break out of the marked loop");
            return SU;
        }
        if (curmask != t->bodymask) Mark(masked, t->node);
        if (masked.count(t->node)) {
            Mark(isbreak ? brkto : cntto, t->node);
            pend.insert(t->node);
        }
        return SU;
    }

    Shape CReturn(Return *r) {
        if (r->finishes || r->vals.size() > 1) {
            Decline(r, "a return of several values");
            return SU;
        }
        const CCtl *t = nullptr;
        for (auto i = (int)cctl.size() - 1; i >= 0 && !t; i--)
            if (cctl[i].sf && cctl[i].sf == r->target) t = &cctl[i];
        if (!t) {
            Decline(r, "a return out of the marked loop");
            return SU;
        }
        auto node = t->node;
        if (!r->vals.empty()) {
            C(r->vals[0]);
            NeedLane(r->vals[0]);
        }
        Mark(retto, node);
        pend.insert(node);
        return SU;
    }

    Shape CCall(Call *c) {
        if (c->builtin == B_ASSERT && !c->lowered) {
            auto an = c->ArgNodes();
            CV(an[0]);
            if (!IsBoolT(an[0]->exprtype)) Decline(c, "an assert of a value that is no bool");
            return SU;
        }
        Decline(c, c->spec && c->spec->sf
                       ? cat("a call of `", c->spec->sf->name, "` with arguments that differ "
                             "between iterations")
                       : string("a call with arguments that differ between iterations"));
        return SV;
    }

    bool Classify() {
        if (!cg.Dupable(loop->body) || !cg.DupLocal(loop->vdef)) {
            why = "a body the compiler cannot emit twice";
            whyline = loop->line;
            return false;
        }
        for (auto pass = 0; pass < 100; pass++) {
            changed = false;
            nmask = curmask = 0;
            pend.clear();
            cctl.clear();
            eshape.clear();
            diverts.clear();
            minbits = 64;
            maxbits = 0;
            // The binders: a range's counter and a sequence's index are
            // linear, a sequence's element differs per lane.
            for (auto d : { loop->vdef, loop->idxdef })
                if (d) {
                    auto &b = vars[d];
                    b.shape = seqelem && d == loop->vdef ? SV : SL;
                    b.declmask = 0;
                    b.stride = 1;
                    b.body = true;
                }
            if (seqelem) Count(seqelem);
            cctl.push_back({ loop, 0, nullptr, true });
            CBlock(loop->body);
            if (!why.empty()) return false;
            if (!changed) {
                // A lane unit of the narrowest varying number, but no value
                // of more than four registers.
                unit = maxbits ? std::max(minbits, maxbits / 4) : 32;
                return true;
            }
        }
        why = "internal: the shapes of its values do not settle";
        whyline = loop->line;
        return false;
    }

    // ------------------------------------------------------------------
    // Emission.

    string U;       // The lane unit, as the layer's macros take it.
    string ctr;     // The marked loop's counter, lane 0's iteration.
    // A varying local's vector, a linear one's scalar (lane 0's value), and
    // the mask each varying local was declared under.
    unordered_map<const VarDef *, string> vname, vdeclm;
    unordered_map<const Node *, bool> unimemo;

    struct Val {
        Shape sh = SU;
        string s;               // SU: a C scalar. SL: lane 0's. SV: a vector, or a mask for a bool.
        TypeExpr *t = nullptr;  // The type of s as C has it (SU: what it converts to).
        int64_t stride = 0;
    };

    struct Ctl {
        const Node *node = nullptr;
        bool isloop = false;
        bool masked = false;
        string act;             // A masked loop's lanes still in it; a carried loop's mask.
        string brk, cnt;        // Masks of the lanes a break or return, a continue took.
        string brklbl, cntlbl;  // Where every lane jumps alike.
        bool usedbrk = false, usedcnt = false;
        string res;             // An inlined body's result.
        TypeExpr *rt = nullptr;
        SFunction *sf = nullptr;
    };
    vector<Ctl> ctl;

    template<typename... Ts> void L(const Ts &...a) { cg.L(a...); }

    bool Uni(Node *n) {
        auto it = unimemo.find(n);
        if (it != unimemo.end()) return it->second;
        auto u = UniTree(n);
        unimemo[n] = u;
        return u;
    }
    Shape ShapeOf(Node *n) {
        auto it = eshape.find(n);
        return it == eshape.end() ? SU : it->second;
    }

    string VT(const TypeExpr *t) { return cat("GS_V(", TN(t), ", ", U, ")"); }
    string MT() { return cat("GS_VM(", U, ")"); }
    string NewV(const TypeExpr *t, const string &init) {
        auto n = cg.T();
        L(VT(t), " ", n, " = ", init, ";");
        return n;
    }
    string NewM(const string &init) {
        auto n = cg.T();
        L(MT(), " ", n, " = ", init, ";");
        return n;
    }
    string Op1(const char *op, const TypeExpr *t, const string &a) {
        return cat("gs_v", op, "(", TN(t), ", ", U, ", ", a, ")");
    }
    string Op2(const char *op, const TypeExpr *t, const string &a, const string &b) {
        return cat("gs_v", op, "(", TN(t), ", ", U, ", ", a, ", ", b, ")");
    }
    string MOp1(const char *op, const string &a) { return cat("gs_vm", op, "(", U, ", ", a, ")"); }
    string MOp2(const char *op, const string &a, const string &b) {
        return cat("gs_vm", op, "(", U, ", ", a, ", ", b, ")");
    }
    string MTrue() { return cat("gs_vmtrue(", U, ")"); }
    string MFalse() { return cat("gs_vmfalse(", U, ")"); }
    string All(const string &m) { return m.empty() ? MTrue() : m; }
    string Any(const string &m) { return cat("gs_vany(", U, ", ", m, ")"); }
    // a & b and a & ~b as masks, "" being every lane.
    string And(const string &a, const string &b) {
        if (a.empty()) return b;
        if (b.empty()) return a;
        return NewM(MOp2("and", a, b));
    }
    string AndNot(const string &a, const string &b) {
        return NewM(a.empty() ? MOp1("not", b) : MOp2("andn", a, b));
    }
    string OrAll(const vector<string> &ms) {
        auto x = ms[0];
        for (size_t i = 1; i < ms.size(); i++) x = MOp2("or", x, ms[i]);
        return x;
    }

    // x as a scalar of t's C type that a macro may name more than once.
    static bool SimpleText(const string &x) {
        if (x.empty() || x.size() > 40) return false;
        for (auto c : x)
            if (!isalnum((unsigned char)c) && c != '_' && c != '.') return false;
        return true;
    }
    string Scalar(const string &x, const TypeExpr *t) {
        auto ct = IsBoolT(t) ? string("uint8_t") : cg.CT(const_cast<TypeExpr *>(t), false);
        if (SimpleText(x)) return cat("(", ct, ")", x);
        auto u = cg.T();
        L(ct, " ", u, " = (", ct, ")(", x, ");");
        return u;
    }

    // v as a vector of `want`, converted as C converts a scalar.
    string ToVec(const Val &v, TypeExpr *want) {
        assert(IsNum(want));
        if (v.sh == SU) return cat("gs_vsplat(", TN(want), ", ", U, ", ", Scalar(v.s, want), ")");
        if (v.sh == SL) {
            if (IsInt(want)) return cat("gs_vlin(", TN(want), ", ", U, ", ", v.s, ", ", v.stride, ")");
            // Through i64, which holds every value of the linear's type but a u64's top half.
            if (v.t->intstorage == IS_U64)
                return cat("gs_vconv(u64, ", TN(want), ", ", U, ", gs_vlin(u64, ", U, ", ", v.s, ", ",
                           v.stride, "))");
            return cat("gs_vlin2f(", TN(want), ", ", U, ", (int64_t)(", v.s, "), ", v.stride, ")");
        }
        if (SameT(v.t, want)) return v.s;
        assert(IsNum(v.t));
        return cat("gs_vconv(", TN(v.t), ", ", TN(want), ", ", U, ", ", v.s, ")");
    }
    // v, a bool, as a mask in a variable.
    string ToMask(const Val &v) {
        if (v.sh == SV) return v.s;
        auto u = cg.T();
        L("uint8_t ", u, " = (uint8_t)((", v.s, ") != 0);");
        return NewM(cat("gs_vmsplat(", U, ", ", u, ")"));
    }

    static const char *OpName(TType op) {
        switch (op) {
            case T_PLUS: case T_PLUSEQ: return "add";
            case T_MINUS: case T_MINUSEQ: return "sub";
            case T_MUL: case T_MULEQ: return "mul";
            case T_DIV: case T_DIVEQ: return "div";
            case T_BITAND: case T_ANDEQ: return "and";
            case T_BITOR: case T_OREQ: return "or";
            case T_XOR: case T_XOREQ: return "xor";
            case T_SHL: case T_SHLEQ: return "shl";
            case T_SHR: case T_SHREQ: return "shr";
            default: return nullptr;
        }
    }

    // A uniform value, through the scalar emitter. Under a mask, one that
    // can abort runs only where a lane is on, as the scalar loop would run it.
    Val GenUni(Node *n, const string &m) {
        auto t = cg.OperandT(n->exprtype);
        if (m.empty() || Spec(n)) {
            auto x = cg.GenVal(n);
            return { SU, x, t };
        }
        auto u = cg.T();
        L(IsBoolT(t) ? string("uint8_t") : cg.CT(t, false), " ", u, " = 0;");
        L("if (", Any(m), ") {");
        cg.ind++;
        auto x = cg.GenVal(n);
        L(u, " = ", x, ";");
        cg.ind--;
        L("}");
        return { SU, u, t };
    }

    // A linear value: lane 0's, in a scalar of its own.
    Val GenLin(Node *n) {
        if (auto id = Is<Ident>(n)) return { SL, vname[id->vdef], id->vdef->type, vars[id->vdef].stride };
        if (auto c = Is<AsCast>(n)) {
            auto v = GenLin(c->child);
            auto ct = cg.CT(c->totype, false);
            auto b = cg.T();
            L(ct, " ", b, " = (", ct, ")(", v.s, ");");
            return { SL, b, c->totype, v.stride };
        }
        auto b = Is<Binary>(n);
        assert(b);
        auto lt = cg.OperandT(b->left->exprtype);
        auto leftlin = ShapeOf(b->left) == SL;
        auto lin = GenLin(leftlin ? b->left : b->right);
        auto uni = cg.GenVal(leftlin ? b->right : b->left);
        auto x = leftlin ? cg.ArithX(b->op, lt, lin.s, uni, b->line)
                         : cg.ArithX(b->op, lt, uni, lin.s, b->line);
        auto ct = cg.CT(lt, false);
        auto t = cg.T();
        L(ct, " ", t, " = ", x, ";");
        return { SL, t, lt, lin.stride };
    }

    Val Gen(Node *n, const string &m) {
        if (Uni(n)) return GenUni(n, m);
        switch (n->nkind) {
            case NK_Ident: {
                auto id = static_cast<Ident *>(n);
                if (id->vdef == elemref) return Loaded(SeqPlace(), "");
                auto &v = vars[id->vdef];
                if (v.shape == SL) return { SL, vname[id->vdef], id->vdef->type, v.stride };
                return { SV, vname[id->vdef], id->vdef->type };
            }
            case NK_Unary: return GenUnary(static_cast<Unary *>(n), m);
            case NK_Binary: return GenBinary(static_cast<Binary *>(n), m);
            case NK_AsCast: return GenCast(static_cast<AsCast *>(n), m);
            case NK_Index: return GenLoad(static_cast<Index *>(n), m);
            case NK_IfExpr: {
                Val v;
                If(static_cast<IfExpr *>(n), m, &v);
                return v;
            }
            case NK_Block: {
                Val v;
                Stmts(static_cast<Block *>(n), m, &v);
                return v;
            }
            case NK_InlineBlock: {
                Val v;
                Inline(static_cast<InlineBlock *>(n), m, &v);
                return v;
            }
            default: cg.Fail(n->line, "internal: the lane lowering met a value it did not classify");
        }
    }

    Val GenUnary(Unary *u, const string &m) {
        auto c = Gen(u->child, m);
        auto ot = cg.OperandT(u->child->exprtype);
        if (u->op == T_NOT) return { SV, NewM(MOp1("not", ToMask(c))), cg.ast.booltype };
        if (u->op == T_MINUS) return { SV, NewV(ot, Op1("neg", ot, ToVec(c, ot))), ot };
        // `~x` as C computes it: on x as it is, an int where it is narrower,
        // and then at the operand's type.
        auto at = c.sh == SU ? ot : c.t;
        auto wt = Bits(at) < 32 ? cg.ast.inttypes[IS_I32] : at;
        auto x = NewV(wt, Op1("not", wt, ToVec(c, wt)));
        if (SameT(wt, ot)) return { SV, x, ot };
        return { SV, NewV(ot, ToVec({ SV, x, wt }, ot)), ot };
    }

    Val GenLogic(Binary *b, const string &m) {
        auto isand = b->op == T_ANDAND;
        auto bt = cg.ast.booltype;
        auto l = Gen(b->left, m);
        auto spec = Spec(b->right);
        if (l.sh == SU) {
            // Every lane goes the same way at the left operand.
            auto lu = cg.T();
            L("uint8_t ", lu, " = (uint8_t)((", l.s, ") != 0);");
            if (spec) {
                auto r = Gen(b->right, m);
                auto lm = NewM(cat("gs_vmsplat(", U, ", ", lu, ")"));
                return { SV, NewM(MOp2(isand ? "and" : "or", lm, ToMask(r))), bt };
            }
            auto res = NewM(isand ? MFalse() : MTrue());
            L("if (", isand ? "" : "!", lu, ") {");
            cg.ind++;
            auto r = Gen(b->right, m);
            L(res, " = ", ToMask(r), ";");
            cg.ind--;
            L("}");
            return { SV, res, bt };
        }
        auto lm = ToMask(l);
        if (spec) {
            auto r = Gen(b->right, m);
            return { SV, NewM(MOp2(isand ? "and" : "or", lm, ToMask(r))), bt };
        }
        // The right operand under the lanes the left sends on to it.
        auto rm = isand ? And(m, lm) : AndNot(m, lm);
        auto res = NewM(lm);
        L("if (", Any(rm), ") {");
        cg.ind++;
        auto r = Gen(b->right, rm);
        L(res, " = ", MOp2(isand ? "and" : "or", lm, ToMask(r)), ";");
        cg.ind--;
        L("}");
        return { SV, res, bt };
    }

    Val GenBinary(Binary *b, const string &m) {
        auto op = b->op;
        if (op == T_ANDAND || op == T_OROR) return GenLogic(b, m);
        if (ShapeOf(b) == SL) return GenLin(b);
        auto lt = cg.OperandT(b->left->exprtype);
        auto isbool = IsBoolT(lt);
        auto l = Gen(b->left, m);
        // The left operand's value as it is before the right one runs.
        string lx = isbool ? ToMask(l) : ToVec(l, lt);
        if (!Spec(b->right)) lx = isbool ? NewM(lx) : NewV(lt, lx);
        auto r = Gen(b->right, m);
        const char *cmp = nullptr;
        switch (op) {
            case T_LT: cmp = "lt"; break;
            case T_GT: cmp = "gt"; break;
            case T_LTEQ: cmp = "le"; break;
            case T_GTEQ: cmp = "ge"; break;
            case T_EQ: cmp = "eq"; break;
            case T_NEQ: cmp = "ne"; break;
            default: break;
        }
        if (cmp) {
            if (isbool) {
                auto x = NewM(MOp2("xor", lx, ToMask(r)));
                return { SV, op == T_NEQ ? x : NewM(MOp1("not", x)), cg.ast.booltype };
            }
            return { SV, NewM(Op2(cmp, lt, lx, ToVec(r, lt))), cg.ast.booltype };
        }
        if (op != T_MOD && !OpName(op))
            cg.Fail(b->line, "internal: the lane lowering met an operator it did not classify");
        return { SV, Arith(op, lt, lx, r, b->right, SafeDivisor(b), m, b->line), lt };
    }

    Val GenCast(AsCast *c, const string &m) {
        if (ShapeOf(c) == SL) return GenLin(c);
        auto v = Gen(c->child, m);
        auto tt = c->totype;
        auto st = v.sh == SU ? cg.OperandT(c->child->exprtype) : v.t;
        // A float to an integer wraps as `as` defines it (§6.3); the rest
        // convert as C does.
        if (IsInt(tt) && st->kind == TY_FLT)
            return { SV, NewV(tt, cat("gs_vf2i(", TN(st), ", ", TN(tt), ", ", U, ", ", ToVec(v, st), ")")), tt };
        return { SV, NewV(tt, ToVec(v, tt)), tt };
    }

    // The elements an Index at a linear index names: a pointer to element 0,
    // the length, and lane 0's index, after the bounds check BCE kept.
    struct Place {
        string p, n, b;
        TypeExpr *elem = nullptr;
    };
    Place GenPlace(Index *ix, const string &m) {
        auto lv = cg.GenLoc(ix->obj);
        if (lv.t->kind == TY_REF) cg.DerefLoc(lv);
        auto v = cg.ArrayView(lv);
        Place pl;
        pl.elem = v.elem;
        auto ect = cg.CT(v.elem);
        pl.p = cg.T();
        L(ect, " *", pl.p, " = ", v.typedelems ? v.elems : cat("(", ect, " *)(", v.elems, ")"), ";");
        pl.n = cg.T();
        L("int64_t ", pl.n, " = ", v.len, ";");
        auto iv = GenLin(ix->idx);
        pl.b = cg.T();
        L("int64_t ", pl.b, " = (int64_t)(", iv.s, ");");
        if (!ix->nobc) {
            if (m.empty()) L("gs_vidxlin(", U, ", ", pl.b, ", ", pl.n, ", ", cg.LocArgs(ix->line), ");");
            else L("gs_vidxlin_m(", U, ", ", pl.b, ", ", pl.n, ", ", m, ", ", cg.LocArgs(ix->line), ");");
        }
        return pl;
    }
    string LoadX(const Place &pl, const string &m) {
        auto mt = MemT(pl.elem);
        return m.empty() ? cat("gs_vload(", TN(mt), ", ", U, ", ", pl.p, " + ", pl.b, ")")
                         : cat("gs_vload_m(", TN(mt), ", ", U, ", ", pl.p, ", ", pl.b, ", ", pl.n, ", ",
                               m, ")");
    }
    void Store(const Place &pl, const string &m, const Val &v) {
        auto mt = MemT(pl.elem);
        auto x = IsBoolT(pl.elem) ? cat("gs_vm2i(u8, ", U, ", ", ToMask(v), ")") : ToVec(v, pl.elem);
        if (m.empty()) L("gs_vstore(", TN(mt), ", ", U, ", ", pl.p, " + ", pl.b, ", ", x, ");");
        else L("gs_vstore_m(", TN(mt), ", ", U, ", ", pl.p, ", ", pl.b, ", ", pl.n, ", ", m, ", ", x, ");");
    }
    Val Loaded(const Place &pl, const string &m) {
        auto v = NewV(MemT(pl.elem), LoadX(pl, m));
        if (IsBoolT(pl.elem)) return { SV, NewM(cat("gs_vi2m(u8, ", U, ", ", v, ")")), cg.ast.booltype };
        return { SV, v, pl.elem };
    }
    Val GenLoad(Index *ix, const string &m) { return Loaded(GenPlace(ix, m), m); }
    // The elements of the sequence the vector's iterations are at, which the
    // loop's bound keeps inside it.
    Place SeqPlace() { return { seqp, seqn, ctr, seqelem }; }

    // An integer / or % of a by r (§6.2). A divisor that is the same in
    // every lane is tested once, where a lane is on, and divides as one
    // vector operation; one that differs divides lane by lane, as the scalar
    // operation does and checks.
    string IntDiv(bool div, TypeExpr *lt, const string &ax, const Val &r, Node *divisor, bool safe,
                  const string &m, Line line) {
        auto tn = TN(lt);
        // The Euclidean remainder by a power of two is the low bits.
        if (auto lit = Is<IntLit>(divisor); lit && !div && !lit->uns && lit->val > 0 &&
                                            (lit->val & (lit->val - 1)) == 0)
            return NewV(lt, Op2("and", lt, ax, cat("gs_vsplat(", tn, ", ", U, ", ", CodeGen::IntStr(lit->val - 1), ")")));
        auto loc = cg.LocArgs(line);
        if (r.sh != SU)
            return NewV(lt, cat(div ? "gs_vdivl(" : "gs_vmodl(", tn, ", ", U, ", ", ax, ", ", ToVec(r, lt),
                                ", ", All(m), ", ", loc, ")"));
        auto ct = cg.CT(lt, false);
        auto d = cg.T();
        L(ct, " ", d, " = (", ct, ")(", r.s, ");");
        auto a = NewV(lt, ax);
        auto kx = cat(div ? "gs_vdivk(" : "gs_vmodk(", tn, ", ", U, ", ", a, ", ", d, ")");
        if (safe) return NewV(lt, kx);
        L("if (", m.empty() ? string() : cat(Any(m), " && "), d, " == 0) gs_divfail(", loc, ");");
        auto res = NewV(lt, cat("gs_vzero(", tn, ", ", U, ")"));
        if (IsUnsigned(lt->intstorage)) {
            L("if (", d, " != 0) ", res, " = ", kx, ";");
            return res;
        }
        // x / -1 is -x, which i64.min has none of, and x % -1 is 0.
        L("if (", d, " == -1) {");
        cg.ind++;
        if (div) {
            if (Bits(lt) == 64) {
                auto least = NewM(Op2("eq", lt, a, cat("gs_vsplat(i64, ", U, ", ", CodeGen::IntStr(INT64_MIN), ")")));
                L("if (", Any(And(m, least)), ") gs_divovf(", loc, ");");
            }
            L(res, " = ", Op1("neg", lt, a), ";");
        }
        cg.ind--;
        L("} else if (", d, " != 0) {");
        cg.ind++;
        L(res, " = ", kx, ";");
        cg.ind--;
        L("}");
        return res;
    }
    // a op b at t, for every operator of arithmetic.
    string Arith(TType op, TypeExpr *t, const string &a, const Val &r, Node *rnode, bool safe,
                 const string &m, Line line) {
        auto div = op == T_DIV || op == T_DIVEQ, mod = op == T_MOD || op == T_MODEQ;
        if ((div || mod) && IsInt(t)) return IntDiv(div, t, a, r, rnode, safe, m, line);
        if (mod) return NewV(t, Op2("fmod", t, a, ToVec(r, t)));
        return NewV(t, Op2(OpName(op), t, a, ToVec(r, t)));
    }

    // ------------------------------------------------------------------
    // Statements. Each returns the mask what follows it runs under.

    static bool SpecAssign(Spmd &s, Node *n) {
        if (auto a = Is<Assign>(n))
            return a->op != T_DOTASSIGN && !a->pointee && (Is<Ident>(a->lval) || Is<Index>(a->lval)) &&
                   a->op != T_DIVEQ && a->op != T_MODEQ && s.Spec(a->rhs) &&
                   (!Is<Index>(a->lval) || s.Spec(static_cast<Index *>(a->lval)->idx));
        if (auto i = Is<IncDec>(n)) return Is<Ident>(i->lval) != nullptr;
        return false;
    }
    // A break, a continue, or a return of a value that costs nothing to
    // compute: its lanes joining a mask, and a blend.
    bool LightJump(Node *s) {
        if (s->nkind == NK_Break || s->nkind == NK_Continue) return true;
        if (auto r = Is<Return>(s)) return r->vals.empty() || Spec(r->vals[0]);
        return false;
    }
    // An arm of blends and nothing else: cheaper run for no lane than
    // branched around.
    bool Light(Node *a) {
        if (!a) return true;
        if (cg.spmdguard) return false;
        if (auto b = Is<Block>(a)) {
            if (b->stmts.size() > 8) return false;
            for (auto s : b->stmts) {
                if (s == b->stmts.back() && !b->tail && LightJump(s)) break;
                auto it = diverts.find(s);
                if (it != diverts.end() && !it->second.empty()) return false;
                if (!SpecDecl(s) && !SpecAssign(*this, s)) return false;
            }
            return !b->tail || Spec(b->tail) || SpecAssign(*this, b->tail) || LightJump(b->tail);
        }
        if (auto f = Is<IfExpr>(a)) return Spec(f->cond) && Light(f->thenb) && Light(f->elseb);
        return Spec(a) || SpecAssign(*this, a);
    }
    // An arm of assignments to locals and nothing else, an `if` of such arms
    // on a varying condition included: what Merge computes for every lane.
    bool PureStmt(Node *s, int &n) {
        if (++n > 12) return false;
        if (SpecDecl(s)) return true;
        if (auto a = Is<Assign>(s)) {
            auto id = Is<Ident>(a->lval);
            return id && id->vdef != elemref && SpecAssign(*this, s);
        }
        if (auto i = Is<IncDec>(s)) {
            auto id = Is<Ident>(i->lval);
            return id && id->vdef != elemref;
        }
        if (auto f = Is<IfExpr>(s))
            return ShapeOf(f->cond) != SU && Spec(f->cond) && PureArm(f->thenb, n) &&
                   (!f->elseb || PureArm(f->elseb, n));
        return false;
    }
    bool PureArm(Node *a, int &n) {
        if (auto b = Is<Block>(a)) {
            for (auto s : b->stmts)
                if (!PureStmt(s, n)) return false;
            return !b->tail || PureStmt(b->tail, n);
        }
        return PureStmt(a, n);
    }
    bool PureArms(IfExpr *f) {
        auto n = 0;
        return !cg.spmdguard && PureArm(f->thenb, n) && (!f->elseb || PureArm(f->elseb, n));
    }
    // An arm that is a value and the declarations it reads.
    bool LightValue(Node *a) {
        if (auto b = Is<Block>(a)) return SpecBlock(b);
        return Spec(a);
    }

    void UniStmt(Node *s, const string &m) {
        if (m.empty() || SpecDecl(s) || SpecAssign(*this, s)) {
            cg.GenStmt(s);
        } else {
            L("if (", Any(m), ") {");
            cg.ind++;
            cg.GenStmt(s);
            cg.ind--;
            L("}");
        }
        cg.termjump = false;
    }

    void Decl(VarDecl *vd, const string &m) {
        auto d = vd->defs[0];
        auto init = vd->inits.empty() ? nullptr : vd->inits[0];
        if (vars[d].shape == SL) {
            auto lin = GenLin(init);
            vname[d] = lin.s;
            return;
        }
        string x;
        if (IsBoolT(d->type)) x = init ? ToMask(Gen(init, m)) : MFalse();
        else x = init ? ToVec(Gen(init, m), d->type) : cat("gs_vzero(", TN(d->type), ", ", U, ")");
        auto name = cg.Unique2(cat(cg.Sanitize(d->name), "_v"));
        L(IsBoolT(d->type) ? MT() : VT(d->type), " ", name, " = ", x, ";");
        vname[d] = name;
        vdeclm[d] = m;
    }

    // While Merge runs an arm: the locals the arm has assigned, each under a
    // name of the arm's own.
    vector<const VarDef *> *phi = nullptr;

    // d = x in the lanes of m: the one place a varying local takes a value.
    void SetVar(const VarDef *d, const string &m, const string &x) {
        if (phi) {
            if (std::find(phi->begin(), phi->end(), d) == phi->end()) phi->push_back(d);
            vname[d] = IsBoolT(d->type) ? NewM(x) : NewV(d->type, x);
            return;
        }
        Blend(d->type, vname[d], vdeclm[d], m, x);
    }

    // An `if` on a varying condition whose arms only assign locals (PureArms).
    // Each arm computes what it assigns into temporaries, for every lane and
    // from the values before the `if`, and each local assigned then takes the
    // arm's value its lane's condition picks: one select per local, and the
    // arms' operations side by side, where blending statement by statement
    // would chain the second arm's behind the first's.
    void Merge(IfExpr *f, const string &m, const string &cm) {
        auto saved = vname;
        auto outer = phi;
        vector<const VarDef *> assigned;
        unordered_map<const VarDef *, string> tn, en;
        phi = &assigned;
        Arm(f->thenb, m, nullptr);
        for (auto d : assigned) tn[d] = vname[d];
        vname = saved;
        if (f->elseb) {
            Arm(f->elseb, m, nullptr);
            for (auto d : assigned)
                if (saved.count(d) && vname[d] != saved[d]) en[d] = vname[d];
            vname = saved;
        }
        phi = outer;
        for (auto d : assigned) {
            if (!saved.count(d)) continue;   // Declared in an arm, and gone with it.
            auto a = tn.count(d) ? tn[d] : saved[d];
            auto b = en.count(d) ? en[d] : saved[d];
            SetVar(d, m, IsBoolT(d->type)
                             ? cat("gs_vmsel(", U, ", ", cm, ", ", a, ", ", b, ")")
                             : cat("gs_vsel(", TN(d->type), ", ", U, ", ", cm, ", ", a, ", ", b, ")"));
        }
    }

    // name = x in the lanes of m and as it was in the others.
    void Blend(const TypeExpr *t, const string &name, const string &m, const string &x) {
        if (IsBoolT(t)) L(name, " = gs_vmsel(", U, ", ", All(m), ", ", x, ", ", name, ");");
        else L(name, " = gs_vsel(", TN(t), ", ", U, ", ", All(m), ", ", x, ", ", name, ");");
    }
    // The same for a local declared under the mask dm: under that mask every
    // lane the local exists for is on.
    void Blend(const TypeExpr *t, const string &name, const string &dm, const string &m,
               const string &x) {
        if (m == dm) L(name, " = ", x, ";");
        else Blend(t, name, m, x);
    }

    void VarAssign(Assign *a, const VarDef *d, const string &m) {
        auto t = d->type;
        auto name = vname[d];
        string x;
        if (IsBoolT(t)) {
            x = ToMask(Gen(a->rhs, m));
        } else if (a->op == T_ASSIGN) {
            x = ToVec(Gen(a->rhs, m), t);
        } else {
            // The old value is read before the right side runs.
            auto old = Spec(a->rhs) ? name : NewV(t, name);
            x = Arith(a->op, t, old, Gen(a->rhs, m), a->rhs, SafeLit(a->rhs), m, a->line);
        }
        SetVar(d, m, x);
    }

    // An assignment to elements: the place, its check, the old value where
    // the operator reads it, then the right side, as the scalar loop orders them.
    void StoreAssign(Assign *a, const Place &pl, const string &m) {
        if (a->op == T_ASSIGN) {
            Store(pl, m, Gen(a->rhs, m));
            return;
        }
        auto old = Loaded(pl, m);
        Store(pl, m, { SV, Arith(a->op, pl.elem, old.s, Gen(a->rhs, m), a->rhs, SafeLit(a->rhs), m, a->line),
                       pl.elem });
    }

    void IncDecStmt(IncDec *i, const string &m) {
        auto name = i->op == T_INC ? "add" : "sub";
        auto id = Is<Ident>(i->lval);
        if (id && id->vdef != elemref) {
            auto d = id->vdef;
            auto t = d->type;
            SetVar(d, m, Op2(name, t, vname[d], cat("gs_vsplat(", TN(t), ", ", U, ", 1)")));
            return;
        }
        auto pl = id ? SeqPlace() : GenPlace(static_cast<Index *>(i->lval), m);
        auto old = Loaded(pl, m);
        Store(pl, m, { SV, NewV(pl.elem, Op2(name, pl.elem, old.s, cat("gs_vsplat(", TN(pl.elem), ", ", U, ", 1)"))),
                       pl.elem });
    }

    // The mask after a statement that takes lanes of the constructs `targets`.
    string Narrow(const string &m, const vector<const Node *> &targets) {
        vector<string> accs;
        for (auto t : targets)
            for (auto &c : ctl)
                if (c.node == t) {
                    if (!c.brk.empty()) accs.push_back(c.brk);
                    if (!c.cnt.empty()) accs.push_back(c.cnt);
                }
        if (accs.empty()) return m;
        return AndNot(m, accs.size() == 1 ? accs[0] : NewM(OrAll(accs)));
    }

    string Stmt(Node *s, string m) {
        if (Uni(s)) {
            UniStmt(s, m);
            return m;
        }
        switch (s->nkind) {
            case NK_VarDecl: Decl(static_cast<VarDecl *>(s), m); break;
            case NK_Assign: {
                auto a = static_cast<Assign *>(s);
                auto id = Is<Ident>(a->lval);
                if (id && id->vdef == elemref) StoreAssign(a, SeqPlace(), m);
                else if (id) VarAssign(a, id->vdef, m);
                else StoreAssign(a, GenPlace(static_cast<Index *>(a->lval), m), m);
                break;
            }
            case NK_IncDec: IncDecStmt(static_cast<IncDec *>(s), m); break;
            case NK_IfExpr: If(static_cast<IfExpr *>(s), m, nullptr); break;
            case NK_While: case NK_ForLoop: case NK_LoopExpr: Loop(s, m); break;
            case NK_Break: case NK_Continue: Jump(s, m); break;
            case NK_Return: Ret(static_cast<Return *>(s), m); break;
            case NK_Block: Stmts(static_cast<Block *>(s), m, nullptr); break;
            case NK_InlineBlock: Inline(static_cast<InlineBlock *>(s), m, nullptr); break;
            case NK_Call: Assert(static_cast<Call *>(s), m); break;
            default: Gen(s, m); break;   // A value nothing takes: what it runs still runs.
        }
        auto it = diverts.find(s);
        if (it != diverts.end() && !it->second.empty()) m = Narrow(m, it->second);
        return m;
    }

    // A block's statements under m and, where `tail` is given, its value.
    string Stmts(Block *b, string m, Val *tail) {
        for (auto s : b->stmts) m = Stmt(s, m);
        if (b->tail) {
            if (tail && !cg.IsVoidT(b->tail->exprtype)) *tail = Gen(b->tail, m);
            else m = Stmt(b->tail, m);
        }
        return m;
    }

    // An arm of an if: a block or, for an else, any expression.
    void Arm(Node *a, const string &m, Val *v) {
        if (auto b = Is<Block>(a)) Stmts(b, m, v);
        else if (v) *v = Gen(a, m);
        else Stmt(a, m);
    }
    bool HasValue(Node *a) {
        if (auto b = Is<Block>(a)) return b->tail && !cg.IsVoidT(b->tail->exprtype);
        return !cg.IsVoidT(a->exprtype);
    }

    void If(IfExpr *f, const string &m, Val *out) {
        auto rt = cg.OperandT(f->exprtype);
        if (out && (cg.IsVoidT(rt) || !f->elseb)) out = nullptr;
        auto isbool = out && IsBoolT(rt);
        auto put = [&](const string &res, const Val &v, const string &am) {
            if (v.s.empty()) return;   // The arm left: it has no value.
            if (isbool) L(res, " = gs_vmsel(", U, ", ", All(am), ", ", ToMask(v), ", ", res, ");");
            else L(res, " = gs_vsel(", TN(rt), ", ", U, ", ", All(am), ", ", ToVec(v, rt), ", ", res, ");");
        };
        auto fresh = [&]() { return isbool ? NewM(MFalse()) : NewV(rt, cat("gs_vzero(", TN(rt), ", ", U, ")")); };
        auto c = Gen(f->cond, m);
        if (c.sh == SU) {
            // Every lane takes the same arm: a C branch around the lowered arms.
            string res;
            if (out) res = fresh();
            L("if (", c.s, ") {");
            cg.ind++;
            Val tv;
            Arm(f->thenb, m, out && HasValue(f->thenb) ? &tv : nullptr);
            if (out) put(res, tv, m);
            cg.ind--;
            if (f->elseb) {
                L("} else {");
                cg.ind++;
                Val ev;
                Arm(f->elseb, m, out && HasValue(f->elseb) ? &ev : nullptr);
                if (out) put(res, ev, m);
                cg.ind--;
            }
            L("}");
            if (out) *out = { SV, res, rt };
            return;
        }
        auto cm = ToMask(c);
        if (out && LightValue(f->thenb) && LightValue(f->elseb)) {
            // Two values and nothing else: a select.
            Val tv, ev;
            Arm(f->thenb, m, &tv);
            Arm(f->elseb, m, &ev);
            auto tx = isbool ? ToMask(tv) : ToVec(tv, rt);
            auto ex = isbool ? ToMask(ev) : ToVec(ev, rt);
            auto res = isbool ? NewM(cat("gs_vmsel(", U, ", ", cm, ", ", tx, ", ", ex, ")"))
                              : NewV(rt, cat("gs_vsel(", TN(rt), ", ", U, ", ", cm, ", ", tx, ", ", ex, ")"));
            *out = { SV, res, rt };
            return;
        }
        if (!out && PureArms(f)) {
            Merge(f, m, cm);
            return;
        }
        auto mt = And(m, cm);
        auto mf = f->elseb ? AndNot(m, cm) : string();
        string res;
        if (out) res = fresh();
        auto arm = [&](Node *a, const string &am) {
            auto light = Light(a);
            if (!light) {
                L("if (", Any(am), ") {");
                cg.ind++;
            }
            Val v;
            Arm(a, am, out && HasValue(a) ? &v : nullptr);
            if (out) put(res, v, am);
            if (!light) {
                cg.ind--;
                L("}");
            }
        };
        arm(f->thenb, mt);
        if (f->elseb) arm(f->elseb, mf);
        if (out) *out = { SV, res, rt };
    }

    void Loop(Node *n, const string &m) {
        auto w = Is<While>(n);
        auto fl = Is<ForLoop>(n);
        auto lp = Is<LoopExpr>(n);
        auto body = w ? w->body : fl ? fl->body : lp->body;
        CodeGen::ViewScope vs(cg, w ? w->hoistrefs : fl ? fl->hoistrefs : lp->hoistrefs,
                              w ? w->hoistfields : fl ? fl->hoistfields : lp->hoistfields);
        Ctl c;
        c.node = n;
        c.isloop = true;
        c.masked = masked.count(n) != 0;
        vector<const Node *> out;
        if (auto dv = diverts.find(n); dv != diverts.end()) out = dv->second;
        // A counted loop's bounds, once, the low one first.
        TypeExpr *ct = nullptr;
        string k, hi;
        Val hv;
        auto kvary = false;
        if (fl) {
            auto r = Is<RangeExpr>(fl->iter);
            ct = r ? r->exprtype : fl->iter->exprtype;
            auto cct = cg.CT(ct, false);
            kvary = vars[fl->vdef].shape == SV;
            if (kvary) {
                k = NewV(ct, ToVec(Gen(r->lo, m), ct));
                vname[fl->vdef] = k;
            } else {
                string lo = "0";
                if (r) lo = Gen(r->lo, m).s;
                k = cg.LocalName(fl->vdef);
                L(cct, " ", k, " = (", cct, ")(", lo, ");");
            }
            hv = Gen(r ? r->hi : fl->iter, m);
            if (hv.sh == SU) {
                hi = cg.T();
                L(cct, " ", hi, " = (", cct, ")(", hv.s, ");");
            } else {
                hv = { SV, NewV(ct, ToVec(hv, ct)), ct };
            }
        }
        if (c.masked) {
            c.act = NewM(All(m));
            if (brkto.count(n)) c.brk = NewM(MFalse());
            auto hascnt = cntto.count(n) != 0;
            ctl.push_back(c);
            auto ci = ctl.size() - 1;
            auto act = c.act;
            if (kvary) vdeclm[fl->vdef] = act;
            L(fl && !kvary ? cat("for (;; ", k, "++) {") : string("for (;;) {"));
            cg.ind++;
            if (hascnt) ctl[ci].cnt = NewM(MFalse());
            // The loop's own test takes lanes out of it.
            if (w) {
                auto cv = Gen(w->cond, act);
                if (cv.sh == SU) L("if (!(", cv.s, ")) break;");
                else L(act, " = ", MOp2("and", act, ToMask(cv)), ";");
            } else if (fl) {
                if (hv.sh == SU && !kvary) {
                    L("if (!(", k, " < ", hi, ")) break;");
                } else {
                    auto kx = kvary ? k : cat("gs_vsplat(", TN(ct), ", ", U, ", ", k, ")");
                    auto hx = hv.sh == SV ? hv.s : cat("gs_vsplat(", TN(ct), ", ", U, ", ", hi, ")");
                    L(act, " = ", MOp2("and", act, Op2("lt", ct, kx, hx)), ";");
                }
            }
            L("if (!", Any(act), ") break;");
            Stmts(body, act, nullptr);
            // The lanes a break took, or a return through the loop, are out of it.
            vector<string> accs;
            if (!ctl[ci].brk.empty()) accs.push_back(ctl[ci].brk);
            for (auto t : out)
                for (auto &o : ctl)
                    if (o.node == t) {
                        if (!o.brk.empty()) accs.push_back(o.brk);
                        if (!o.cnt.empty()) accs.push_back(o.cnt);
                    }
            if (!accs.empty()) L(act, " = ", MOp2("andn", act, OrAll(accs)), ";");
            if (kvary)
                L(k, " = gs_vsel(", TN(ct), ", ", U, ", ", act, ", ",
                  Op2("add", ct, k, cat("gs_vsplat(", TN(ct), ", ", U, ", 1)")), ", ", k, ");");
            cg.ind--;
            L("}");
            ctl.pop_back();
            return;
        }
        // Every lane in the loop runs each iteration, unless a return in the
        // body took it: the loop then has a mask of its own, thinned between
        // iterations.
        c.brklbl = cg.Lbl();
        c.cntlbl = cg.Lbl();
        if (!out.empty()) c.act = NewM(All(m));
        ctl.push_back(c);
        auto ci = ctl.size() - 1;
        auto lm = out.empty() ? m : c.act;
        L(fl ? cat("for (; ", k, " < ", hi, "; ", k, "++) {") : string("for (;;) {"));
        cg.ind++;
        if (w) {
            auto cv = Gen(w->cond, lm);
            L("if (!(", cv.s, ")) break;");
        }
        if (!out.empty()) L("if (!", Any(lm), ") break;");
        auto me = Stmts(body, lm, nullptr);
        if (!out.empty() && me != lm) L(lm, " = ", me, ";");
        if (ctl[ci].usedcnt) L(ctl[ci].cntlbl, ":;");
        cg.ind--;
        L("}");
        if (ctl[ci].usedbrk) L(ctl[ci].brklbl, ":;");
        ctl.pop_back();
    }

    void Jump(Node *n, const string &m) {
        auto isbreak = n->nkind == NK_Break;
        auto ci = ctl.size();
        while (ci-- > 0)
            if (ctl[ci].isloop) break;
        auto &c = ctl[ci];
        if (c.masked) {
            auto &acc = isbreak ? c.brk : c.cnt;
            L(acc, " = ", m.empty() ? MTrue() : MOp2("or", acc, m), ";");
        } else {
            (isbreak ? c.usedbrk : c.usedcnt) = true;
            L("goto ", isbreak ? c.brklbl : c.cntlbl, ";");
        }
    }

    void Ret(Return *r, const string &m) {
        auto find = [&]() {
            auto ci = ctl.size();
            while (ci-- > 0)
                if (ctl[ci].sf == r->target) break;
            return ci;
        };
        if (!r->vals.empty()) {
            auto v = Gen(r->vals[0], m);
            auto &c = ctl[find()];
            if (!c.res.empty()) Blend(c.rt, c.res, m, IsBoolT(c.rt) ? ToMask(v) : ToVec(v, c.rt));
        }
        auto &c = ctl[find()];
        L(c.brk, " = ", m.empty() ? MTrue() : MOp2("or", c.brk, m), ";");
    }

    // An inlined body: its returns take their lanes out of the rest of it.
    void Inline(InlineBlock *ib, const string &m, Val *out) {
        auto rt = cg.OperandT(ib->exprtype);
        if (out && cg.IsVoidT(rt)) out = nullptr;
        Ctl c;
        c.node = ib;
        c.sf = ib->sf;
        c.masked = true;
        auto hasret = retto.count(ib) != 0;
        if (hasret) {
            c.brk = NewM(MFalse());
            if (out) {
                c.rt = rt;
                c.res = IsBoolT(rt) ? NewM(MFalse()) : NewV(rt, cat("gs_vzero(", TN(rt), ", ", U, ")"));
            }
        }
        ctl.push_back(c);
        Val tail;
        auto me = Stmts(ib->body, m, out ? &tail : nullptr);
        ctl.pop_back();
        if (!out) return;
        if (hasret) {
            if (!tail.s.empty()) Blend(rt, c.res, me, IsBoolT(rt) ? ToMask(tail) : ToVec(tail, rt));
            *out = { SV, c.res, rt };
            return;
        }
        // The body's value, at the type the call has.
        if (IsBoolT(rt)) *out = tail;
        else if (tail.sh == SU) *out = { SU, cat("((", cg.CT(rt, false), ")(", tail.s, "))"), rt };
        else if (SameT(tail.t, rt)) *out = tail;
        else *out = { SV, NewV(rt, ToVec(tail, rt)), rt };
    }

    void Assert(Call *c, const string &m) {
        auto an = c->ArgNodes();
        auto ok = ToMask(Gen(an[0], m));
        auto bad = AndNot(m, ok);
        L("if (", Any(bad), ") gs_abort(GS_E_ASSERT, ", cg.LocArgs(c->line), ");");
    }

    // The vector loop: whole vectors of iterations from the counter on, every
    // lane on, leaving the counter where the scalar loop takes over. A
    // range's counter is its binder; a sequence's counts its elements.
    void Emit(TypeExpr *ct, const string &counter, const string &hiv, bool fromzero) {
        ctr = counter;
        U = cat(unit);
        auto w = cat("GS_VW(", U, ")");
        string more;
        if (IntBits(ct->intstorage) < 64) more = cat("(int64_t)", hiv, " - (int64_t)", ctr, " >= ", w);
        else if (fromzero && !IsUnsigned(ct->intstorage)) more = cat(hiv, " - ", ctr, " >= ", w);
        else more = cat(ctr, " < ", hiv, " && (uint64_t)", hiv, " - (uint64_t)", ctr, " >= (uint64_t)", w);
        L("for (; ", more, "; ", ctr, " += ", w, ") {");
        cg.ind++;
        if (seqelem) {
            if (loop->idxdef) vname[loop->idxdef] = ctr;
            if (!elemref) {
                vname[loop->vdef] = Loaded(SeqPlace(), "").s;
                vdeclm[loop->vdef] = "";
            }
        } else {
            vname[loop->vdef] = ctr;
        }
        Ctl c;
        c.node = loop;
        c.isloop = true;
        c.masked = masked.count(loop) != 0;
        if (c.masked) c.cnt = NewM(MFalse());
        else c.cntlbl = cg.Lbl();
        ctl.push_back(c);
        Stmts(loop->body, "", nullptr);
        if (ctl[0].usedcnt) L(ctl[0].cntlbl, ":;");
        ctl.pop_back();
        cg.ind--;
        L("}");
    }
};

// One line per marked loop under GOOSE_SPMD_REPORT: lowered, or what kept it
// from being. A loop the optimizer copied into several callers reports once.
inline void CodeGen::SpmdNote(const ForLoop *f, const string &msg) {
    if (!spmdreport) return;
    auto file = f->line.fileidx >= 0 && f->line.fileidx < (int)ast.sources.size()
                    ? ast.sources[f->line.fileidx].first : string("?");
    auto line = cat(file, ":", f->line.line, ": simd for: ", msg);
    if (spmdnoted.insert(line).second) fprintf(stderr, "%s\n", line.c_str());
}

// A `simd for` over a range, a count or a sequence (`seq`, its elements),
// lowered where the body allows it: under GS_SPMD the counter and the vector
// loop over whole vectors of iterations, and then the scalar loop, which
// `scalar` emits from the head it is given. With the lane layer that loop
// runs the iterations left over, from where the counter stands; without it
// (MSVC, TinyCC, a debug build) it is the loop as it has always been
// written, counter and pragma included, which is the form MSVC's vectorizer
// takes. False, and nothing emitted, where the loop is not lowered.
inline bool CodeGen::SpmdLoop(ForLoop *f, TypeExpr *ct, const string &ctr, const string &lov,
                              const string &hiv, bool fromzero,
                              const function<void(const string &)> &scalar, const ArrView *seq) {
    if (!spmdon) return false;
    if (linedirs) {
        SpmdNote(f, "not lowered: built for a debugger");
        return false;
    }
    if (!f->reductions.empty()) {
        SpmdNote(f, cat("not lowered: a reduction (line ", f->line.line, ")"));
        return false;
    }
    Spmd s(*this, f);
    if (seq) {
        if (!Spmd::IsLane(seq->elem)) {
            SpmdNote(f, cat("not lowered: elements that are neither numbers nor bools (line ",
                            f->line.line, ")"));
            return false;
        }
        s.seqelem = seq->elem;
        if (f->byref) s.elemref = f->vdef;
    }
    if (!s.Classify()) {
        SpmdNote(f, cat("not lowered: ", s.why, " (line ", s.whyline.line, ")"));
        return false;
    }
    SpmdNote(f, cat("lowered, unit ", s.unit));
    L("{");
    ind++;
    L("#if GS_SPMD");
    auto hi = hiv;
    if (seq) {
        // The elements stay where they are and as many as they are: a marked
        // loop's body grows and shrinks nothing it captures.
        hi = T();
        L("int64_t ", hi, " = ", hiv, ";");
    }
    // A C type by its own name, which stays declared here, under the test
    // (HoistAggregateDecls).
    L(seq ? string("int64_t") : CT(ct, false), " ", ctr, " = ", lov, ";");
    {
        NameScope ns(*this);
        if (seq) {
            auto ect = CT(seq->elem);
            s.seqp = T();
            L(ect, " *", s.seqp, " = ", seq->typedelems ? seq->elems : cat("(", ect, " *)(", seq->elems, ")"),
              ";");
            s.seqn = hi;
        }
        s.Emit(ct, ctr, hi, fromzero);
    }
    L("#endif");
    // The iterations left over are fewer than a vector's: nothing for the C
    // compiler to vectorize.
    auto pad = string((size_t)ind * 4, ' ');
    auto ict = seq ? string("int64_t") : CT(ct);
    scalar(cat("#if GS_SPMD\n", pad, "GS_SPMD_REST\n", pad, "for (; ", ctr, " < ", hi, "; ", ctr,
               "++) {\n", pad, "#else\n", pad, "GS_SIMD_LOOP\n", pad, "for (", ict, " ", ctr, " = ", lov,
               "; ", ctr, " < ", seq ? cat("(", hiv, ")") : hiv, "; ", ctr, "++) {\n", pad, "#endif"));
    ind--;
    L("}");
    return true;
}

}  // namespace goose
