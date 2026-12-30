// Goose compiler — a `simd for` body lowered to lanes and masks (§11.3,
// implementation.md §6.16). The C compiler vectorizes a marked
// loop under its independence pragma only where the body is straight-line
// code. Here the compiler makes the lanes itself: the loop runs GS_VW(U)
// consecutive iterations at once over the lane layer of runtime.h, every
// value that differs between them a vector and every branch on one a mask,
// and the scalar loop runs the iterations a whole vector does not cover. A
// chunk of a `par simd for` is such a loop too, in the function a thread
// runs it in (CodeGen::EmitParBody).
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
//
// Values. A lane holds a number or a bool. A struct of them, nested structs
// flattened, is a vector per leaf (a mask for a bool), and a fixed array of
// either that the body declares is a C array of those vectors, indexed where
// the index is the same in every lane. A reference to a variable of the
// body, to a field of one or to the loop's own element is another name of
// that place, resolved here and never a pointer. In memory a struct keeps
// its layout: an element's leaf is loaded and stored at the element's
// stride.
//
// A statement none of this covers (a call the optimizer left, a match on a
// value that differs) runs lane by lane through the scalar emitter, on C
// copies of the lanes' variables, where it neither leaves itself nor
// declares what a lane cannot hold; the loop is not lowered otherwise.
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

    // The leaves of a value the lanes can hold: the value itself where it is
    // a number or a bool, and those of a fixed struct's fields in order,
    // nested structs flattened. None for any other type.
    struct Leaf {
        TypeExpr *t;
        string path;    // The C members from the value to the leaf: ".org.x".
    };
    static constexpr size_t MAXLEAVES = 64;
    unordered_map<const TypeExpr *, vector<Leaf>> leafmemo;
    const vector<Leaf> &Leaves(TypeExpr *t) {
        auto it = leafmemo.find(t);
        if (it != leafmemo.end()) return it->second;
        vector<Leaf> ls;
        auto ok = t != nullptr;
        function<void(TypeExpr *, const string &)> rec = [&](TypeExpr *tt, const string &path) {
            if (!ok) return;
            if (IsLane(tt)) {
                ls.push_back({ tt, path });
                ok = ls.size() <= MAXLEAVES;
                return;
            }
            if (!tt || tt->kind != TY_STRUCT || tt->lq || !cg.IsFix(tt)) {
                ok = false;
                return;
            }
            auto si = cg.SI(tt);
            for (size_t i = 0; i < si->st->fields.size(); i++) {
                auto &f = si->st->fields[i];
                if (f.ispad) continue;
                if (f.hidden) ok = false;
                rec(si->ftypes[i], cat(path, ".", cg.Sanitize(f.name)));
            }
        };
        if (ok) rec(t, "");
        if (!ok) ls.clear();
        return leafmemo[t] = ls;
    }
    bool IsAgg(TypeExpr *t) { return t && t->kind == TY_STRUCT && !Leaves(t).empty(); }
    bool Low(TypeExpr *t) { return IsLane(t) || IsAgg(t); }
    // Among the leaves of struct type t, those of its field f: the first's
    // index and their count.
    pair<int, int> FieldLeaves(TypeExpr *t, int f) {
        auto si = cg.SI(t);
        auto first = 0;
        for (auto i = 0; i < f; i++)
            if (!si->st->fields[(size_t)i].ispad) first += (int)Leaves(si->ftypes[(size_t)i]).size();
        return { first, (int)Leaves(si->ftypes[(size_t)f]).size() };
    }
    // A fixed array a local of the body can be as vectors: one C array of
    // them per leaf of its elements.
    static constexpr int64_t MAXARRAY = 256;
    bool IsArr(TypeExpr *t) {
        if (!t || t->kind != TY_ARRAY || t->arr->akind != A_FIXED || !Low(t->arr->sub)) return false;
        auto n = cg.ArrSize(t->arr);
        return n > 0 && n * (int64_t)Leaves(t->arr->sub).size() <= MAXARRAY;
    }

    // ------------------------------------------------------------------
    // Classification.

    struct Var {
        Shape shape = SU;
        int declmask = -1;      // The mask its declaration runs under.
        int64_t stride = 1;     // SL: the step from lane to lane.
        bool body = false;      // Declared by the body, and the body's to write.
        int cnest = 0;          // The conditional constructs around its declaration.
        // A 64-bit integer one declaration gives one value: its stretches,
        // each narrow or not, and what a narrow one relies on.
        struct Stretch {
            bool narrow;
            uint32_t needs;
            int wideline;
            int writes;
        };
        bool nar = false;
        vector<Stretch> stretches;
    };
    unordered_map<const VarDef *, Var> vars;
    unordered_map<const Node *, Shape> eshape;
    // A reference local of the body and the place it is another name of: a
    // variable, a field of one, or another such local.
    unordered_map<const VarDef *, Node *> aliasof;
    set<const Node *> aliasinits;
    // Loops, the marked one included, whose lanes leave one by one: a varying
    // condition or bound, or a break or continue under one.
    set<const Node *> masked;
    // Loops every lane runs alike, out of which a return in the body takes lanes.
    set<const Node *> carried;
    set<const Node *> brkto, cntto;   // Masked loops a break, a continue leaves.
    set<const Node *> retto;          // Inlined bodies a return leaves.
    // Per statement: the constructs around it whose lanes it can take away.
    unordered_map<const Node *, vector<const Node *>> diverts;
    // Statements that run lane by lane through the scalar emitter: why, and
    // the variables around each, which is every variable it names but those
    // of its own constructs and of the enclosing function.
    struct LaneStmt {
        string why;
        Line line;
        set<const VarDef *> env;    // The body's variables declared ahead of it.
    };
    unordered_map<const Node *, LaneStmt> perlane;
    vector<const Node *> perlaneorder;
    // The variables the pass has met the declarations of, in order.
    vector<const VarDef *> order;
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
    // The iteration's own element as a variable of the lanes (Promote): a
    // local of the body the binder is another name of, and which of its
    // leaves the body names and writes.
    VarDef *ownvd = nullptr;
    vector<char> ownused, ownwritten;

    // A reduction of the loop (§11.3): a variable of the lanes for as long as
    // the vector loop runs, each lane accumulating its own iterations from
    // the operation's identity, and folded into the enclosing function's
    // variable behind it (Emit).
    ReduceOp *Reduction(const VarDef *d) {
        for (auto &[r, op] : loop->reductions)
            if (r == d) return &op;
        return nullptr;
    }
    // Nodes and variables whose value comes of a reduction's variable, or
    // which are behind a test of one, as in an inlined `min`, whose `b < a`
    // bounds `b` by what `a` can be: in the lanes the variable is not the
    // scalar loop's, whose interval is recorded.
    set<const void *> accumulated;
    void FindAccumulated() {
        if (loop->reductions.empty()) return;
        for (auto more = true; more;) {
            more = false;
            auto add = [&](const void *k) { more = accumulated.insert(k).second || more; };
            // Behind such a test, to the end of the inlined body it is in, a
            // `return` under it being one more way past it.
            auto behind = false;
            function<bool(Node *)> walk = [&](Node *n) {
                if (!n) return false;
                auto acc = false;
                if (auto id = Is<Ident>(n))
                    acc = id->vdef && (Reduction(id->vdef) || accumulated.count(id->vdef));
                auto outer = behind;
                auto tests = n->nkind == NK_IfExpr || n->nkind == NK_MatchExpr || n->nkind == NK_While;
                RunChildren(n, [&](Node *ch) {
                    auto of = walk(ch);
                    acc = of || acc;
                    if (tests && of) behind = true;
                });
                if (n->nkind == NK_InlineBlock || n == loop->body) behind = outer;
                if (!acc && !behind) return false;
                add(n);
                if (auto vd = Is<VarDecl>(n)) {
                    for (auto d : vd->defs) add(d);
                } else if (auto a = Is<Assign>(n)) {
                    if (auto d = RootVar(a->lval)) add(d);
                }
                // What a statement writes leaves it by its variables alone.
                return acc && n->exprtype && !cg.IsVoidT(n->exprtype);
            };
            walk(loop->body);
        }
    }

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
    // The numbers of a value that is a vector per leaf.
    void CountT(TypeExpr *t) {
        if (!t) return;
        if (t->kind == TY_ARRAY) t = t->arr->sub;
        for (auto &l : Leaves(t)) Count(l.t);
    }
    template<typename S> void Mark(S &s, const Node *n) {
        if (s.insert(n).second) changed = true;
    }
    // A variable the body declares, under the current mask.
    void Declare(const VarDef *d, bool writable = true) {
        auto &v = vars[d];
        v.declmask = curmask;
        v.body = writable;
        v.cnest = cnest;
        v.nar = false;
        v.stretches.clear();
        order.push_back(d);
    }

    // ------------------------------------------------------------------
    // Narrow integers. Goose's own integer is 64 bits, two registers a value
    // in a loop of 32-bit floats. Bounds-check elimination records the
    // interval of each 64-bit integer the body computes (Ast::lanefacts), in
    // the values the scalar loop has; one that fits 32 bits the lanes
    // compute as an i32, with the 32-bit operations, which cannot wrap on
    // values that fit. A variable is stored so for a stretch of its life
    // every write of which fits: a stretch runs from the declaration, or
    // from an assignment to every lane the variable exists for (one under
    // the mask and at the nesting of its declaration), to the next such
    // assignment, which starts a vector of its own.
    const Ast::LaneFacts *facts = nullptr;
    bool assume = false;        // Emitted for the values the loop's entry test admits.
    uint32_t usable = 0;        // The assumptions that test can make.
    uint32_t needs = 0;         // Those the lanes emitted so far rely on.
    // The constructs around the pass that run their statements for some
    // values only: arms, loop bodies, the right operand of && and ||.
    int cnest = 0;
    // The write a stretch starts at: the variable and which of its stretches.
    unordered_map<const void *, pair<const VarDef *, int>> stretchat;
    // Variables that stay as wide as declared: one a reference names, one a
    // statement run lane by lane writes.
    set<const VarDef *> wideonly;

    static bool Wide64(const TypeExpr *t) { return IsInt(t) && Bits(t) == 64; }
    static bool In32(const Ast::LaneRange &r) { return r.lo >= INT32_MIN && r.hi <= INT32_MAX; }
    // The interval of a node's value, or of a variable's after the write
    // `key`, where this emission can rely on one.
    const Ast::LaneRange *RangeAt(const void *key) {
        if (!facts || !cg.spmdranges || accumulated.count(key)) return nullptr;
        auto it = facts->held.find(key);
        auto held = it != facts->held.end() ? &it->second : nullptr;
        if (!assume || (held && In32(*held))) return held;
        auto at = facts->assumed.find(key);
        if (at != facts->assumed.end() && !(at->second.needs & ~usable)) return &at->second;
        return held;
    }
    // Whether it fits 32 bits; what that relies on goes to `acc`.
    bool Fits(const void *key, uint32_t &acc) {
        auto r = RangeAt(key);
        if (!r || !In32(*r)) return false;
        acc |= r->needs;
        return true;
    }
    bool FitsNode(Node *n, uint32_t &acc) {
        if (auto lit = Is<IntLit>(n))
            return lit->val >= INT32_MIN && lit->val <= INT32_MAX && !(lit->uns && lit->val < 0);
        return Fits(n, acc);
    }
    // A write of the body's variable d, which the lanes hold as one vector
    // of 64-bit integers: `key` is what the written value's interval is
    // recorded under.
    void NoteWrite(const VarDef *d, const void *key, bool decl, Line line) {
        auto &v = vars[d];
        if (!v.nar) return;
        if (decl || (v.declmask == curmask && v.cnest == cnest)) {
            stretchat[key] = { d, (int)v.stretches.size() };
            v.stretches.push_back({ true, 0, 0, 0 });
        }
        auto &st = v.stretches.back();
        st.writes++;
        if (st.narrow && !Fits(key, st.needs)) {
            st.narrow = false;
            st.wideline = line.line;
        }
    }
    // The same for a write that is not the variable's own assignment.
    void NoteWide(const VarDef *d) {
        auto &v = vars[d];
        if (v.nar && !v.stretches.empty()) v.stretches.back().narrow = false;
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
    // and runs nothing. A narrowed optional is present only where the
    // scalar loop reaches the use, which may be no lane of the vector.
    static bool PlainPath(Node *n) {
        if (auto id = Is<Ident>(n))
            return id->vdef && id->vdef->type && !IsOptional(id->vdef->type);
        if (auto d = Is<Dot>(n)) return d->IsField() && PlainPath(d->obj);
        return false;
    }

    // What a place expression (a variable, fields of it, an element at an
    // index) stands on: a variable of the body, references to one followed
    // to it; the marked loop's own element; elements of an array in memory;
    // or a variable from outside the body. VALUE for anything else, a value
    // computed on the spot. `owner` is the variable of the body whose own
    // storage the place lies in: its fields, and the elements of an array it
    // holds by value, but nothing a slice or a reference in it leads to.
    struct Root {
        enum Kind : uint8_t { VALUE, LOCAL, ELEM, MEM, OUTER } k = VALUE;
        const VarDef *d = nullptr;
        const VarDef *owner = nullptr;
    };
    Root RootOf(Node *n, int depth = 0) {
        if (depth > 64) return {};
        if (auto id = Is<Ident>(n)) {
            auto d = id->vdef;
            if (!d) return {};
            if (d == elemref) return { Root::ELEM, d, nullptr };
            auto al = aliasof.find(d);
            if (al != aliasof.end()) return RootOf(al->second, depth + 1);
            auto it = vars.find(d);
            if (it != vars.end() && it->second.body) return { Root::LOCAL, d, d };
            return { Root::OUTER, d, nullptr };
        }
        if (auto d = Is<Dot>(n)) return d->IsField() ? RootOf(d->obj, depth + 1) : Root {};
        if (auto ix = Is<Index>(n)) {
            auto r = RootOf(ix->obj, depth + 1);
            if (r.k == Root::VALUE) return r;
            if (r.k == Root::LOCAL && ArrLocal(ix)) return r;
            auto ot = cg.OperandT(ix->obj->exprtype);
            return { Root::MEM, r.d, ot && ot->kind == TY_ARRAY ? r.owner : nullptr };
        }
        return {};
    }
    // Whether ix indexes an array local of the body that is vectors: its
    // elements are then variables, not memory.
    bool ArrLocal(Index *ix) {
        auto id = Is<Ident>(ix->obj);
        if (!id || !id->vdef) return false;
        auto r = RootOf(ix->obj, 1);
        if (r.k != Root::LOCAL || r.d != id->vdef || !IsArr(r.d->type)) return false;
        return vars[r.d].shape != SU;
    }
    // Whether a place in the storage of the body's variable d, reached by
    // indexing, is one the lanes can address: the index is on the array
    // local itself, whose elements become variables, not on a reference to
    // it or on an array inside it.
    bool OwnedIndex(Node *n, const VarDef *d) {
        while (auto dot = Is<Dot>(n)) n = dot->obj;
        auto ix = Is<Index>(n);
        if (!ix) return true;
        auto id = Is<Ident>(ix->obj);
        return id && id->vdef == d && IsArr(d->type);
    }
    // The marked loop's own counter or index: lane 0's value and a step,
    // never a variable in full.
    bool IsBinder(const VarDef *d) {
        return d && (d == loop->idxdef || (d == loop->vdef && !seqelem));
    }
    // The shape of a variable as an expression names it: a reference's is
    // that of what it stands for.
    Shape VShape(const VarDef *d) {
        if (d == elemref) return SV;
        auto al = aliasof.find(d);
        if (al != aliasof.end()) {
            auto r = RootOf(al->second, 1);
            if (r.k == Root::ELEM) return SV;
            if (r.k != Root::LOCAL) return SU;
            d = r.d;
        }
        auto it = vars.find(d);
        return it == vars.end() ? SU : it->second.shape;
    }

    // Whether everything in n is the same in every lane and no jump leaves
    // it: the scalar emitter then writes it as it writes it anywhere.
    bool UniTree(Node *n, vector<const Node *> &in) {
        if (!n) return true;
        switch (n->nkind) {
            case NK_Ident: {
                auto id = static_cast<Ident *>(n);
                return !id->vdef || VShape(id->vdef) == SU;
            }
            case NK_VarDecl:
                for (auto d : static_cast<VarDecl *>(n)->defs)
                    if (VShape(d) != SU) return false;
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
        if (perlane.count(n)) return false;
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

    // What a call of an extern is to the lanes: one of the functions that
    // have a lane operation, or a pure C function of numbers and bools,
    // called once per lane.
    enum LaneFn : uint8_t { LF_NONE, LF_SQRT, LF_ABS, LF_FLOOR, LF_CEIL, LF_TRUNC, LF_CAST, LF_CALL };
    LaneFn LaneFnOf(Call *c) {
        if (c->builtin >= 0 || !c->spec || !c->dispatch.empty() || c->fvbody || c->lowered) return LF_NONE;
        auto sp = c->spec;
        auto sf = sp->sf;
        if (!sf->isextern || !sf->ispure || !sf->dylib.empty() || sf->takesloc || sf->readsalltops)
            return LF_NONE;
        if (sp->rets.size() != 1 || !IsLane(sp->rets[0]) || sp->argtypes.empty()) return LF_NONE;
        for (auto t : sp->argtypes)
            if (!IsLane(t)) return LF_NONE;
        if (c->ArgNodes().size() != sp->argtypes.size()) return LF_NONE;
        auto at = sp->argtypes[0], rt = sp->rets[0];
        auto &cn = sf->cname;
        if (sp->argtypes.size() == 1 && at->kind == TY_FLT && SameT(at, rt)) {
            auto f32 = at->fltstorage == FS_F32;
            if (cn == (f32 ? "gs_sqrtf" : "gs_sqrt")) return LF_SQRT;
            if (cn == (f32 ? "fabsf" : "fabs")) return LF_ABS;
            if (cn == (f32 ? "floorf" : "floor")) return LF_FLOOR;
            if (cn == (f32 ? "ceilf" : "ceil")) return LF_CEIL;
            if (cn == (f32 ? "truncf" : "trunc")) return LF_TRUNC;
        }
        if (sp->argtypes.size() == 1 && IsNum(at) && IsNum(rt) && Bits(at) == Bits(rt)) {
            auto b32 = Bits(at) == 32;
            if (at->kind == TY_FLT && IsInt(rt) && cn == (b32 ? "gs_f32_to_bits" : "gs_f64_to_bits"))
                return LF_CAST;
            if (IsInt(at) && rt->kind == TY_FLT && cn == (b32 ? "gs_f32_from_bits" : "gs_f64_from_bits"))
                return LF_CAST;
        }
        return LF_CALL;
    }

    // Whether the members of struct or number type t are all floats.
    bool AllFlt(TypeExpr *t) {
        if (!t) return false;
        if (t->kind == TY_FLT) return true;
        if (!IsAgg(t)) return false;
        for (auto &l : Leaves(t))
            if (l.t->kind != TY_FLT) return false;
        return true;
    }

    // Whether n is a value that can be computed whatever the mask: it runs
    // nothing but arithmetic, so it can neither abort, loop nor write.
    bool Spec(Node *n) {
        if (!n) return true;
        switch (n->nkind) {
            case NK_IntLit: case NK_FltLit: case NK_BoolLit: return true;
            case NK_NullLit: return IsIndexOpt(n->exprtype);
            case NK_Ident: return PlainPath(n);
            case NK_Unary: {
                auto u = static_cast<Unary *>(n);
                if (u->op == T_BITAND)
                    return (!n->exprtype || n->exprtype->kind != TY_REF) && PlainPath(u->child);
                return Spec(u->child);
            }
            case NK_Binary: {
                auto b = static_cast<Binary *>(n);
                if (b->op == T_DOTEQ || b->op == T_DOTNEQ) return false;
                if (b->op == T_DIV || b->op == T_MOD) {
                    auto lt = cg.OperandT(b->left->exprtype), rt = cg.OperandT(b->right->exprtype);
                    if (!lt || !rt) return false;
                    if (AllFlt(lt) && AllFlt(rt) ? b->op == T_MOD : !SafeLit(b->right)) return false;
                }
                return Spec(b->left) && Spec(b->right);
            }
            case NK_AsCast: {
                auto c = static_cast<AsCast *>(n);
                return !(c->totype && c->totype->ix && !c->nobc) && Spec(c->child);
            }
            case NK_Dot: {
                auto d = static_cast<Dot *>(n);
                if (d->member >= 0) return PlainPath(d->obj);
                return d->IsField() && (PlainPath(d->obj) || Spec(d->obj));
            }
            case NK_StructLit: {
                for (auto &fi : static_cast<StructLit *>(n)->inits)
                    if (!Spec(fi.val)) return false;
                return true;
            }
            case NK_Call: {
                auto c = static_cast<Call *>(n);
                if (c->builtin == B_DEFAULT) return true;
                auto lf = LaneFnOf(c);
                if (lf == LF_NONE || lf == LF_CALL) return false;
                for (auto a : c->ArgNodes())
                    if (!Spec(a)) return false;
                return true;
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
    // A literal divisor is safe to speculate. BCE's proof of positivity
    // (nonneg) holds only in lanes that reach the division.
    static bool SafeLit(Node *divisor) {
        auto lit = Is<IntLit>(divisor);
        return lit && lit->val != 0 && (lit->uns || lit->val != -1);
    }
    // An integer division: one that checks its operands, one that BCE shows
    // cannot abort, and one that needs no test of them at all.
    enum DivKind { DIV_CHECKED, DIV_SAFE, DIV_PLAIN };
    static DivKind DivisorKind(Binary *b) {
        return b->nonneg || SafeLit(b->right) ? DIV_PLAIN : b->safediv ? DIV_SAFE : DIV_CHECKED;
    }
    static DivKind DivisorKind(Assign *a) {
        return SafeLit(a->rhs) ? DIV_PLAIN : a->safediv ? DIV_SAFE : DIV_CHECKED;
    }
    bool SpecDecl(Node *s) {
        auto vd = Is<VarDecl>(s);
        if (!vd || vd->byref || vd->defs.size() != 1 || vd->inits.size() > 1) return false;
        if (aliasof.count(vd->defs[0])) return true;    // Another name: nothing runs.
        return vd->inits.empty() || Spec(vd->inits[0]);
    }
    // Declarations of such values and a value: an inlined min or abs.
    bool SpecBlock(Block *b) {
        for (auto s : b->stmts)
            if (!SpecDecl(s)) return false;
        return b->tail && Spec(b->tail);
    }

    // What an arm costs to run for every lane, in operations, a division or
    // a square root as several: what decides between computing an arm for
    // no lane and branching around it.
    int Cost(Node *n) {
        if (!n) return 0;
        auto c = 0;
        auto width = [&](Node *x) {
            auto t = x->exprtype ? cg.OperandT(x->exprtype) : nullptr;
            return t && IsAgg(t) ? (int)Leaves(t).size() : 1;
        };
        switch (n->nkind) {
            case NK_Binary: {
                auto b = static_cast<Binary *>(n);
                auto div = b->op == T_DIV || b->op == T_MOD;
                c = (div && !SafeLit(b->right) ? 6 : 1) * width(n);
                break;
            }
            case NK_Unary: case NK_AsCast: c = width(n); break;
            case NK_Assign: {
                auto a = static_cast<Assign *>(n);
                c = a->op == T_DIVEQ || a->op == T_MODEQ ? 6 : 1;
                break;
            }
            case NK_Index: c = 4; break;
            case NK_Call: {
                auto lf = LaneFnOf(static_cast<Call *>(n));
                c = lf == LF_SQRT ? 6 : lf == LF_CALL || lf == LF_NONE ? 20 : 1;
                break;
            }
            case NK_IfExpr: c = width(n); break;
            default: break;
        }
        RunChildren(n, [&](Node *ch) { c += Cost(ch); });
        return c;
    }
    static constexpr int LIGHTCOST = 24;

    // The body local a write in a uniform subtree reaches is no longer the
    // same in every lane where it was declared under another mask.
    void RaiseLocal(const Node *at, const VarDef *d) {
        if (!Low(d->type) && !IsArr(d->type)) {
            Decline(at, cat("`", d->name, "`, which is neither a number, a bool nor a struct or "
                            "array of them, and differs between iterations"));
            return;
        }
        Raise(d, SV);
    }
    // A uniform subtree: the declarations in it run under the current mask,
    // and a body local it writes that was declared under another is no
    // longer the same in every lane.
    void NoteUni(Node *n) {
        function<void(Node *)> walk = [&](Node *m) {
            if (!m) return;
            if (auto vd = Is<VarDecl>(m)) {
                for (auto d : vd->defs) Declare(d);
                BindAlias(vd);
            }
            if (auto fl = Is<ForLoop>(m))
                for (auto d : { fl->vdef, fl->idxdef })
                    if (d) Declare(d);
            Node *target = nullptr;
            auto pointer = false;
            if (auto a = Is<Assign>(m)) {
                target = a->lval;
                if (a->op == T_DOTASSIGN && aliasof.count(RootVar(a->lval)))
                    Decline(m, "a reference of the body bound anew");
            } else if (auto i = Is<IncDec>(m)) {
                target = i->lval;
            } else if (auto u = Is<Unary>(m); u && u->op == T_BITAND && m->exprtype &&
                                              m->exprtype->kind == TY_REF && !aliasinits.count(m)) {
                target = u->child;
                pointer = true;
            }
            if (target) {
                auto r = RootOf(target);
                if (r.owner && vars[r.owner].declmask != curmask) RaiseLocal(m, r.owner);
                if (r.owner) wideonly.insert(r.owner);
            }
            RunChildren(m, walk);
        };
        walk(n);
    }

    // `let r = &place` and `let r = s`, s such a reference or the loop's own
    // element: r is another name of the place, a variable or a field of one,
    // and stays one, so nothing of it exists as the loop runs.
    bool BindAlias(VarDecl *vd) {
        if (vd->defs.size() != 1 || vd->inits.size() != 1 || vd->byref) return false;
        auto d = vd->defs[0];
        auto init = vd->inits[0];
        if (!d->type || !IsPlainRef(d->type) || !init->exprtype || init->exprtype->kind != TY_REF)
            return false;
        Node *target = nullptr;
        if (auto u = Is<Unary>(init); u && u->op == T_BITAND && PlainPath(u->child)) target = u->child;
        else if (auto id = Is<Ident>(init); id && id->vdef &&
                                            (id->vdef == elemref || aliasof.count(id->vdef)))
            target = init;
        if (!target || RootVar(target) == d || IsBinder(RootVar(target))) return false;
        // What a pass knew before it met the name is found again with it.
        if (!aliasof.count(d)) changed = true;
        aliasof[d] = target;
        aliasinits.insert(init);
        // What a reference names is a variable in full: no lane 0 and a step.
        auto r = RootOf(target);
        if (r.k == Root::LOCAL && vars[r.d].shape == SL) Raise(r.d, SV);
        return true;
    }

    // Only statement boundaries thin the mask after a jump. If evaluating
    // a value can take lanes out of its consumer, the consumer would run
    // for those lanes too (for example the store in x = if c { continue; } else { y }).
    Shape CValue(Node *n) {
        set<const Node *> outer;
        outer.swap(pend);
        auto s = C(n);
        if (!pend.empty()) Decline(n, "a jump out of an expression that computes a value");
        pend.insert(outer.begin(), outer.end());
        return s;
    }

    // A value the lanes hold: a number, a bool or a struct of them, read
    // through a reference where it is one.
    void NeedLow(Node *n) {
        auto t = cg.OperandT(n->exprtype);
        if (!t || t->kind == TY_REF || !Low(t))
            Decline(n, "a value that is neither a number, a bool nor a struct of them, and differs "
                       "between iterations");
    }
    Shape CV(Node *n) {
        auto s = CValue(n);
        if (s != SU || !UniTree(n)) NeedLow(n);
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
                auto r = RootOf(n);
                if (r.k == Root::ELEM || (r.k == Root::LOCAL && r.d != id->vdef)) {
                    // Through a reference: what it names, read.
                    CountT(cg.OperandT(n->exprtype));
                    return SV;
                }
                auto &v = vars[id->vdef];
                if (v.shape == SV) CountT(id->vdef->type);
                return v.shape;
            }
            case NK_Unary: {
                auto u = static_cast<Unary *>(n);
                if (u->op == T_BITAND) {
                    // `&x` where a value is wanted is x (§3.8).
                    if (n->exprtype && n->exprtype->kind != TY_REF) return C(u->child);
                    Decline(n, "a reference to a value that differs between iterations");
                    return SV;
                }
                CV(u->child);
                auto ot = cg.OperandT(u->child->exprtype);
                if (u->op == T_MINUS && IsAgg(ot)) {
                    for (auto &l : Leaves(ot))
                        if (!IsNum(l.t)) Decline(n, "an operation on a value that is no number");
                    CountT(ot);
                    return SV;
                }
                if (u->op == T_NOT ? !IsBoolT(ot) : u->op == T_BITNOT ? !IsInt(ot) : !IsNum(ot))
                    Decline(n, "an operation on a value that is no number");
                Count(ot);
                return SV;
            }
            case NK_Binary: return CBinary(static_cast<Binary *>(n));
            case NK_AsCast: return CCast(static_cast<AsCast *>(n));
            case NK_Index: return CIndex(static_cast<Index *>(n));
            case NK_Dot: return CDot(static_cast<Dot *>(n));
            case NK_StructLit: return CStructLit(static_cast<StructLit *>(n));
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
            case NK_ArrayLit:
                Decline(n, "an array value that differs between iterations");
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
            cnest++;
            CV(b->right);
            cnest--;
            curmask = m0;
            return SV;
        }
        if (op == T_DOTEQ || op == T_DOTNEQ) {
            Decline(b, "a comparison of references that differ between iterations");
            return SV;
        }
        auto lt = cg.OperandT(b->left->exprtype), rt = cg.OperandT(b->right->exprtype);
        auto ls = CV(b->left), rs = CV(b->right);
        auto cmp = op == T_LT || op == T_GT || op == T_LTEQ || op == T_GTEQ || op == T_EQ ||
                   op == T_NEQ;
        if (IsAgg(lt) || IsAgg(rt)) {
            // Member by member (§6.1): two values of one struct type, or one
            // and a number, which every member takes.
            auto at = IsAgg(lt) ? lt : rt;
            auto arith = op == T_PLUS || op == T_MINUS || op == T_MUL || op == T_DIV || op == T_MOD;
            auto ok = cmp ? (op == T_EQ || op == T_NEQ) && IsAgg(lt) && IsAgg(rt)
                          : arith && (IsAgg(lt) || IsNum(lt)) && (IsAgg(rt) || IsNum(rt));
            if (ok && !cmp)
                for (auto &l : Leaves(at)) ok = ok && IsNum(l.t);
            if (ok && IsAgg(lt) && IsAgg(rt)) ok = Leaves(lt).size() == Leaves(rt).size();
            if (!ok) Decline(b, "an operation on values that are no numbers");
            CountT(at);
            return SV;
        }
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

    // Elements of an array in memory, read or written: at the loop's own
    // index, or that plus a uniform, they are GS_VW consecutive ones; at any
    // other index a gather, which only reads.
    bool CPlace(Index *ix, bool write) {
        auto elem = ElemOf(ix);
        if (!UniTree(ix->obj) || !elem) {
            Decline(ix, "an element of an array the body computes");
            return false;
        }
        if (!cg.IsFix(elem)) {
            Decline(ix, "an array whose elements are of no fixed size, at an index that differs "
                        "between iterations");
            return false;
        }
        // Resolve addresses the stored value. The expression type alone
        // may describe what a reference in that storage points at.
        if (elem->kind == TY_REF) {
            Decline(ix, "a reference loaded from an array at an index that differs between iterations");
            return false;
        }
        auto is = CV(ix->idx);
        auto it = cg.OperandT(ix->idx->exprtype);
        if (!IsInt(it)) {
            Decline(ix, "an index that is no integer");
            return false;
        }
        if (is == SL && Stride(ix->idx) == 1) return true;
        if (write) {
            Decline(ix, "an element written at an index that is not the loop's own plus a constant "
                        "(a scatter)");
            return false;
        }
        // A gather. An index whose values fit an i32 is computed as one.
        uint32_t acc = 0;
        if (Bits(it) > 32 && FitsNode(ix->idx, acc)) Count(cg.ast.inttypes[IS_I32]);
        else Count(it);
        return true;
    }
    // The indices on the path of a place: an array local's is the same in
    // every lane, an array's in memory as CPlace has it.
    bool CPath(Node *n, bool write) {
        if (auto d = Is<Dot>(n)) {
            auto ot = cg.OperandT(d->obj->exprtype);
            if (!d->IsField() || !ot || ot->kind != TY_STRUCT ||
                cg.SI(ot)->ftypes[(size_t)d->fieldidx]->kind == TY_REF) {
                Decline(d, "a field that is not stored directly in a struct");
                return false;
            }
            return CPath(d->obj, write);
        }
        auto ix = Is<Index>(n);
        if (!ix) return true;
        if (ArrLocal(ix)) {
            auto is = CValue(ix->idx);
            if (is != SU || !UniTree(ix->idx)) {
                Decline(ix, "an element of an array local at an index that differs between "
                            "iterations");
                return false;
            }
            return true;
        }
        return CPlace(ix, write);
    }
    Shape CIndex(Index *ix) {
        auto t = cg.OperandT(ix->exprtype);
        if (!t || !Low(t)) {
            Decline(ix, "an element that is neither a number, a bool nor a struct of them, at an "
                        "index that differs between iterations");
            return SV;
        }
        if (CPath(ix, false)) CountT(t);
        return SV;
    }
    Shape CDot(Dot *d) {
        if (!d->IsField()) {
            Decline(d, "a property of a value that differs between iterations");
            return SV;
        }
        auto t = cg.OperandT(d->exprtype);
        if (!t || !Low(t)) {
            Decline(d, "a field that is neither a number, a bool nor a struct of them, of a value "
                       "that differs between iterations");
            return SV;
        }
        if (RootOf(d).k == Root::VALUE) {
            if (!IsAgg(cg.OperandT(d->obj->exprtype)))
                Decline(d, "a field of a value that is no struct of numbers and bools");
            CV(d->obj);
        } else if (!CPath(d, false)) {
            return SV;
        }
        CountT(t);
        return SV;
    }
    Shape CStructLit(StructLit *sl) {
        auto t = cg.OperandT(sl->exprtype);
        if (!sl->sinst || !IsAgg(t)) {
            Decline(sl, "a value built of values that differ between iterations, of a type that is "
                        "no struct of numbers and bools");
            return SV;
        }
        auto si = cg.SI(t);
        for (size_t f = 0; f < si->st->fields.size(); f++)
            if (!si->st->fields[f].ispad && !sl->InitFor((int)f)) {
                Decline(sl, "a struct literal that leaves a field out");
                return SV;
            }
        for (auto &fi : sl->inits) CV(fi.val);
        CountT(t);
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
        // A uniform declaration the scalar emitter writes: under a mask it
        // would be written inside the test for a lane (UniStmt) and what it
        // declares gone with that block, unless nothing in it needs the test.
        auto free = curmask == 0;
        if (!free) {
            free = true;
            for (auto i : vd->inits) free = free && Spec(i);
        }
        if (vd->defs.size() != 1 || vd->inits.size() > 1 || vd->byref) {
            if (free && UniTree(vd)) {
                NoteUni(vd);
                return SU;
            }
            Decline(vd, "a declaration of several values, or of a reference, that differ between "
                        "iterations");
            return SU;
        }
        auto d = vd->defs[0];
        auto init = vd->inits.empty() ? nullptr : vd->inits[0];
        Declare(d);
        if (d->type && d->type->kind == TY_REF) {
            if (BindAlias(vd)) return SU;
            if (free && UniTree(vd)) {
                NoteUni(vd);
                return SU;
            }
            Decline(vd, "a reference that differs between iterations");
            return SU;
        }
        auto arr = IsArr(d->type);
        auto lit = arr && init && !UniTree(init) ? Is<ArrayLit>(init) : nullptr;
        auto s = SU;
        if (lit) {
            // An array of values that differ: each element a value of its own.
            if (lit->capexpr) Decline(lit, "an array value that differs between iterations");
            if (lit->fillval) CV(lit->fillval);
            for (auto e : lit->elems) CV(e);
            if (!lit->fillval && (int64_t)lit->elems.size() != cg.ArrSize(d->type->arr))
                Decline(lit, "an array value that differs between iterations");
            s = SV;
        } else if (init) {
            s = CValue(init);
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
            if (!Low(d->type) && !arr) {
                Decline(vd, cat("`", d->name, "`, which is neither a number, a bool nor a struct or "
                                "array of them, and differs between iterations"));
                return SU;
            }
            if (arr && init && !lit && !UniTree(init)) {
                Decline(vd, "an array value that differs between iterations");
                return SU;
            }
            if (init && !arr) NeedLow(init);
            if (s == SL) vars[d].stride = Stride(init);
        }
        Raise(d, s);
        if (vars[d].shape == SV) CountT(d->type);
        if (Wide64(d->type)) {
            vars[d].nar = true;
            NoteWrite(d, d, true, vd->line);
        }
        return SU;
    }

    // An assignment to a local of the body, or into one: a uniform stays one
    // only where it is assigned a uniform value under the mask it was
    // declared under.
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
        if (!Low(vd->type) && !IsArr(vd->type)) {
            Decline(at, cat("`", vd->name, "`, which is neither a number, a bool nor a struct or "
                            "array of them, and differs between iterations"));
            return;
        }
        Raise(vd, SV);
        CountT(vd->type);
    }
    bool CompoundOk(Node *at, TType op, TypeExpr *t) {
        if (op == T_ASSIGN) return true;
        auto arith = op == T_PLUSEQ || op == T_MINUSEQ || op == T_MULEQ || op == T_DIVEQ ||
                     op == T_MODEQ;
        auto ok = IsNum(t);
        if (IsAgg(t) && arith) {
            ok = true;
            for (auto &l : Leaves(t)) ok = ok && IsNum(l.t);
        }
        if (!ok) Decline(at, "a compound assignment to a value that is no number");
        return ok;
    }

    Shape CAssign(Assign *a) {
        if (a->op == T_DOTASSIGN) {
            if (aliasof.count(RootVar(a->lval))) {
                Decline(a, "a reference of the body bound anew");
                return SU;
            }
            if (UniTree(a)) {
                NoteUni(a);
                return SU;
            }
            Decline(a, "a reference bound to a value that differs between iterations");
            return SU;
        }
        auto t = cg.OperandT(a->lval->exprtype);
        auto r = RootOf(a->lval);
        if (r.owner) {
            // Into a variable of the body. An element of an array local that
            // is still one C array is the scalar emitter's where everything
            // about the assignment is uniform, and makes the array vectors
            // where it is not.
            if (r.k == Root::LOCAL && !CPath(a->lval, true)) return SU;
            auto rs = CValue(a->rhs);
            auto uni = UniTree(a->rhs);
            if (rs != SU || !uni) NeedLow(a->rhs);
            auto unil = UniTree(a->lval);
            CVarWrite(a, r.owner, unil ? rs : SV, uni && unil);
            if (vars[r.owner].shape != SU) {
                if (!t || !Low(t)) Decline(a, "an assignment of a value the lanes cannot hold");
                else if (!OwnedIndex(a->lval, r.owner))
                    Decline(a, "an element of an array local reached through a reference or a field");
                else CompoundOk(a, a->op, t);
            }
            if (auto id = Is<Ident>(a->lval); id && id->vdef == r.owner) NoteWrite(r.owner, a, false, a->line);
            else wideonly.insert(r.owner);
            return SU;
        }
        if (r.k == Root::ELEM || (r.k == Root::MEM && !UniTree(a))) {
            if (!t || !Low(t)) {
                Decline(a, "an assignment of a value the lanes cannot hold");
                return SU;
            }
            if (!CPath(a->lval, true)) return SU;
            CV(a->rhs);
            CompoundOk(a, a->op, t);
            CountT(t);
            return SU;
        }
        if (UniTree(a)) {
            NoteUni(a);
            return SU;
        }
        if (r.d) Decline(a, cat("an assignment to `", r.d->name, "`, a variable of the enclosing "
                                "function"));
        else Decline(a, "an assignment through a reference that differs between iterations");
        return SU;
    }

    Shape CIncDec(IncDec *i) {
        auto t = cg.OperandT(i->lval->exprtype);
        auto r = RootOf(i->lval);
        if (r.owner) {
            if (r.k == Root::LOCAL && !CPath(i->lval, true)) return SU;
            auto unil = UniTree(i->lval);
            CVarWrite(i, r.owner, unil ? SU : SV, unil);
            if (vars[r.owner].shape != SU) {
                if (!IsNum(t)) Decline(i, "an increment of a value that is no number");
                else if (!OwnedIndex(i->lval, r.owner))
                    Decline(i, "an element of an array local reached through a reference or a field");
            }
            if (auto id = Is<Ident>(i->lval); id && id->vdef == r.owner) NoteWrite(r.owner, i, false, i->line);
            else wideonly.insert(r.owner);
            return SU;
        }
        if (r.k == Root::ELEM || (r.k == Root::MEM && !UniTree(i))) {
            if (!IsNum(t)) Decline(i, "an increment of a value that is no number");
            else if (CPath(i->lval, true)) Count(t);
            return SU;
        }
        if (UniTree(i)) {
            NoteUni(i);
            return SU;
        }
        Decline(i, "an increment of a variable of the enclosing function");
        return SU;
    }

    Shape CIf(IfExpr *f) {
        auto cs = CV(f->cond);
        if (!IsBoolT(cg.OperandT(f->cond->exprtype)))
            Decline(f, "a condition that is no bool around values that differ between iterations");
        auto mk = cs != SU;
        auto m0 = curmask;
        if (mk) curmask = ++nmask;
        // An arm's statements one by one, as Arm emits them, a uniform
        // block's too: under a mask each uniform statement is tested for a
        // lane on its own, so a declaration that needs the test is the
        // lanes' (CVarDecl) and not the scalar emitter's inside that test.
        auto arm = [&](Node *a) {
            if (auto b = Is<Block>(a)) eshape[a] = CBlock(b);
            else C(a);
        };
        cnest++;
        arm(f->thenb);
        curmask = mk ? ++nmask : m0;
        if (f->elseb) arm(f->elseb);
        cnest--;
        curmask = m0;
        // Its value is a vector of its own, whatever its arms' were: two
        // linear ones are scalars each, and their select is not.
        if (f->elseb) CountT(cg.OperandT(f->exprtype));
        return SV;
    }

    // Whether no jump in n leaves it, and nothing in it is the scalar
    // emitter's to place in a function of its own or at a scope's end.
    bool Closed(Node *n, vector<const Node *> &in) {
        if (!n) return true;
        switch (n->nkind) {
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
                if (!found || r->finishes) return false;
                break;
            }
            case NK_ForLoop: {
                auto fl = static_cast<ForLoop *>(n);
                if (fl->Outlined() || fl->suspends) return false;
                break;
            }
            case NK_Yield: case NK_FnDecl: case NK_FunVal: return false;
            case NK_Defer:
                if (in.empty()) return false;
                break;
            case NK_Call:
                if (static_cast<Call *>(n)->fvbody) return false;
                break;
            default: break;
        }
        auto scope = IsLoop(n) || n->nkind == NK_EarlyBlock || n->nkind == NK_InlineBlock ||
                     n->nkind == NK_Block;
        if (scope) in.push_back(n);
        auto ok = true;
        RunChildren(n, [&](Node *ch) { ok = ok && Closed(ch, in); });
        if (scope) in.pop_back();
        return ok;
    }
    // The variables of the body a statement run lane by lane may write, and
    // whether each is one a lane can hold. A variable outside `env` is the
    // statement's own, or the enclosing function's, which the checker lets
    // no iteration write.
    bool LaneWrites(Node *s, const set<const VarDef *> &env, vector<const VarDef *> &out) {
        auto ok = true;
        auto note = [&](Node *target) {
            auto r = RootOf(target);
            if (!r.owner || !env.count(r.owner)) return;
            if (IsBinder(r.owner) || (!Low(r.owner->type) && !IsArr(r.owner->type))) ok = false;
            if (std::find(out.begin(), out.end(), r.owner) == out.end()) out.push_back(r.owner);
        };
        function<void(Node *)> walk = [&](Node *n) {
            if (!n || !ok) return;
            if (auto a = Is<Assign>(n)) {
                // A reference of the body bound anew would no longer be the
                // name it was taken for.
                auto rv = RootVar(a->lval);
                if (a->op == T_DOTASSIGN && rv && env.count(rv)) ok = false;
                note(a->lval);
            } else if (auto i = Is<IncDec>(n)) {
                note(i->lval);
            } else if (auto u = Is<Unary>(n); u && u->op == T_BITAND && n->exprtype &&
                                              n->exprtype->kind == TY_REF) {
                note(u->child);
            } else if (auto id = Is<Ident>(n); id && id->vdef && n->exprtype &&
                                               n->exprtype->kind == TY_REF) {
                note(n);
            }
            RunChildren(n, walk);
        };
        walk(s);
        return ok;
    }
    // Whether s can run lane by lane: on a C copy of each of the lanes'
    // variables it names, through the scalar emitter, the copies stored back.
    bool CanPerLane(Node *s, const set<const VarDef *> &env) {
        vector<const Node *> in;
        if (!Closed(s, in)) return false;
        if (auto vd = Is<VarDecl>(s)) {
            if (vd->byref) return false;
            for (auto d : vd->defs)
                if (!d->type || !Low(d->type)) return false;
        }
        vector<const VarDef *> out;
        return LaneWrites(s, env, out);
    }
    void CPerLane(Node *s) {
        auto &ls = perlane[s];
        ls.env = Env(order.size());
        vector<const VarDef *> out;
        LaneWrites(s, ls.env, out);
        for (auto d : out) {
            Raise(d, SV);
            CountT(d->type);
            wideonly.insert(d);
        }
        // The vectors it reads are counted where they are declared; what it
        // declares itself is the lanes' from here on.
        if (auto vd = Is<VarDecl>(s))
            for (auto d : vd->defs) {
                Declare(d);
                Raise(d, SV);
                CountT(d->type);
            }
    }

    // A statement of a block: what it diverts, and a new mask after it
    // where it diverts anything. One the lowering does not cover runs lane
    // by lane where it can.
    void CStmt(Node *s) {
        if (perlane.count(s)) {
            diverts[s].clear();
            CPerLane(s);
            return;
        }
        auto why0 = why;
        auto line0 = whyline;
        why.clear();
        auto start = order.size();
        set<const Node *> outer;
        outer.swap(pend);
        C(s);
        if (!why.empty() && pend.empty()) {
            if (CanPerLane(s, Env(start))) {
                auto &ls = perlane[s];
                ls.why = why;
                ls.line = whyline;
                perlaneorder.push_back(s);
                why.clear();
                changed = true;
                // What the statement declares is the lanes' only as it runs.
                order.resize(start);
                CPerLane(s);
            }
        }
        if (why.empty()) {
            why = why0;
            whyline = line0;
        }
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
        return CValue(b->tail);
    }

    Shape CInline(InlineBlock *ib) {
        if (ib->spec && ib->spec->rets.size() == 1 && ib->spec->rets[0]->kind == TY_REF)
            Decline(ib, "a function that returns a reference, on values that differ between "
                        "iterations");
        auto m0 = curmask;
        cctl.push_back({ ib, curmask, ib->sf, false });
        CBlock(ib->body);
        cctl.pop_back();
        curmask = m0;
        pend.erase(ib);
        // As an `if`'s: the value its returns collect in is a vector.
        if (retto.count(ib)) CountT(cg.OperandT(ib->exprtype));
        return SV;
    }

    Shape CLoop(Node *n) {
        auto w = Is<While>(n);
        auto fl = Is<ForLoop>(n);
        auto lp = Is<LoopExpr>(n);
        auto m0 = curmask;
        auto los = SU;
        auto seq = fl && (fl->iterkind == IK_ARRAY || fl->iterkind == IK_SLICE);
        if (fl) {
            // A fork, and a float reduction's blocks and lanes (§11.3),
            // are outlined bodies with an order of their own.
            if (fl->Outlined() || fl->parspec) {
                Decline(n, "a par for, or a loop with a float reduction, in the body");
                return SU;
            }
            if (fl->suspends) {
                Decline(n, "a loop that suspends");
                return SU;
            }
        }
        if (seq) {
            // The elements of a sequence that is the same for every lane, one
            // an iteration: the binder is the scalar loop's, a copy of the
            // element or a pointer to it.
            auto st = cg.OperandT(fl->iter->exprtype);
            auto elem = st && st->kind == TY_SLICE ? st->sub
                        : st && st->kind == TY_ARRAY ? st->arr->sub : nullptr;
            auto fixed = st && st->kind == TY_ARRAY && st->arr->akind == A_FIXED;
            auto ok = elem && UniTree(fl->iter) && !fl->byref && (fl->fixedlen || fixed) &&
                      cg.IsFix(elem) && elem->kind != TY_REF && !cg.IsLargeFixed(elem) &&
                      !(fl->idxdef && (fl->idxdef->type->intstorage != IS_I64 || fl->idxdef->refwrite)) &&
                      (curmask == 0 || PlainPath(fl->iter));
            if (!ok) {
                Decline(n, "a loop over a sequence that differs between iterations, that the body "
                           "can resize, or whose elements it binds by reference");
                return SU;
            }
            NoteUni(fl->iter);
        } else if (fl) {
            if (fl->idxdef) {
                Decline(n, "a counted loop with an index binder, whose body differs between "
                           "iterations");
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
            Declare(fl->vdef, !seq);
            if (fl->idxdef) Declare(fl->idxdef, false);
            if (los != SU) {
                Raise(fl->vdef, SV);
                Count(fl->vdef->type);
            }
        }
        cnest++;
        if (w && CV(w->cond) != SU) Mark(masked, n);
        if (w && !IsBoolT(cg.OperandT(w->cond->exprtype)))
            Decline(n, "a condition that is no bool around values that differ between iterations");
        CBlock(w ? w->body : fl ? fl->body : lp->body);
        cnest--;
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
            CValue(r->vals[0]);
            NeedLow(r->vals[0]);
        }
        Mark(retto, node);
        pend.insert(node);
        return SU;
    }

    Shape CCall(Call *c) {
        if (c->builtin == B_ASSERT && !c->lowered) {
            auto an = c->ArgNodes();
            CV(an[0]);
            if (!IsBoolT(cg.OperandT(an[0]->exprtype))) Decline(c, "an assert of a value that is no bool");
            return SU;
        }
        if (LaneFnOf(c) != LF_NONE) {
            for (auto a : c->ArgNodes()) CV(a);
            for (auto t : c->spec->argtypes) Count(t);
            Count(c->spec->rets[0]);
            return SV;
        }
        Decline(c, c->spec && c->spec->sf
                       ? cat("a call of `", c->spec->sf->name, "` with arguments that differ "
                             "between iterations")
                       : string("a call with arguments that differ between iterations"));
        return SV;
    }

    // `for &x in xs`: x names the iteration's own element, which no other
    // iteration reads or writes. Where the body reaches those elements only
    // through x, and a lane can hold one, the element is a variable of the
    // lanes for the length of a vector's iterations: its leaves are read
    // once, ahead of the body, and those the body can write are stored once,
    // after it. The binder is then one more reference of the body, to that
    // variable. Elsewhere every use of x reads and writes memory.
    void Promote() {
        if (!elemref || !Low(seqelem)) return;
        auto seqvar = RootVar(loop->iter);
        auto &ls = Leaves(seqelem);
        vector<char> used(ls.size()), written(ls.size());
        auto named = false;
        // The leaves a path of fields from the binder names.
        function<bool(Node *, int &, int &, TypeExpr *&)> path = [&](Node *n, int &first, int &count,
                                                                    TypeExpr *&t) {
            if (auto id = Is<Ident>(n)) {
                if (id->vdef != elemref) return false;
                first = 0;
                count = (int)ls.size();
                t = seqelem;
                return true;
            }
            auto d = Is<Dot>(n);
            if (!d || !d->IsField() || !path(d->obj, first, count, t) || !t || t->kind != TY_STRUCT)
                return false;
            auto fl = FieldLeaves(t, d->fieldidx);
            first += fl.first;
            count = fl.second;
            t = cg.SI(t)->ftypes[(size_t)d->fieldidx];
            return true;
        };
        auto mark = [&](Node *n, bool write) {
            auto first = 0, count = 0;
            TypeExpr *t = nullptr;
            if (!path(n, first, count, t)) return false;
            // Only a writable binder can write through a reference. A read-only
            // one may point at a string literal, where even a store of the
            // original value would fault.
            write = write || (n->exprtype && n->exprtype->kind == TY_REF);
            for (auto i = first; i < first + count; i++) {
                used[(size_t)i] = 1;
                if (write && elemref->ref.writable && !seqelem->cq) written[(size_t)i] = 1;
            }
            return true;
        };
        function<void(Node *)> walk = [&](Node *n) {
            if (!n) return;
            if (auto id = Is<Ident>(n); id && id->vdef && id->vdef == seqvar) named = true;
            if (auto a = Is<Assign>(n); a && mark(a->lval, true)) {
                walk(a->rhs);
                return;
            }
            if (auto i = Is<IncDec>(n); i && mark(i->lval, true)) return;
            if (auto u = Is<Unary>(n); u && u->op == T_BITAND &&
                                       mark(u->child, n->exprtype && n->exprtype->kind == TY_REF))
                return;
            if (mark(n, false)) return;
            RunChildren(n, walk);
        };
        walk(loop->body);
        if (named) return;
        ownvd = cg.ast.NewVarDef();
        ownvd->name = elemref->name;
        ownvd->type = seqelem;
        ownvd->line = loop->line;
        ownvd->isvar = true;
        auto id = cg.ast.New<Ident>(loop->line, elemref->name);
        id->vdef = ownvd;
        id->exprtype = seqelem;
        aliasof[elemref] = id;
        ownused = used;
        ownwritten = written;
        elemref = nullptr;
    }
    // The variables around a statement: those declared ahead of it, the
    // first `count` of the pass's, and the marked loop's own.
    set<const VarDef *> Env(size_t count) {
        set<const VarDef *> env(order.begin(), order.begin() + (ptrdiff_t)count);
        for (auto d : { loop->vdef, loop->idxdef })
            if (d) env.insert(d);
        if (ownvd) env.insert(ownvd);
        for (auto &[d, op] : loop->reductions) env.insert(d);
        return env;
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
            order.clear();
            stretchat.clear();
            cnest = 0;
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
            if (ownvd) {
                auto &b = vars[ownvd];
                b.shape = SV;
                b.declmask = 0;
                b.body = true;
                auto &ls = Leaves(seqelem);
                for (size_t i = 0; i < ls.size(); i++)
                    if (ownused[i]) Count(ls[i].t);
            } else if (seqelem && (!elemref || IsLane(seqelem))) {
                CountT(seqelem);
            }
            for (auto &[d, op] : loop->reductions) {
                auto &b = vars[d];
                b.shape = SV;
                b.declmask = 0;
                b.body = true;
                Count(d->type);
            }
            cctl.push_back({ loop, 0, nullptr, true });
            CBlock(loop->body);
            if (!why.empty()) return false;
            if (!changed) {
                // A lane unit of the narrowest varying number, but no value
                // of more than four registers.
                unit = maxbits ? std::max(minbits, maxbits / 4) : 32;
                // A vector is a part of a block's row of GS_RED_LANES lanes.
                if (loop->HasFloatReduction()) unit = std::max(unit, 32);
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
    // A varying local's vectors, one per leaf (masks for bools, and for an
    // array local a C array of them each); a linear one's scalar, lane 0's
    // value. And the mask each varying local was declared under.
    unordered_map<const VarDef *, vector<string>> vname;
    unordered_map<const VarDef *, string> vdeclm;
    unordered_map<const Node *, bool> unimemo;
    // Narrow integers: whether this loop has any (its unit is below 64 bits),
    // the two vectors of a variable that has stretches, as wide as declared
    // and as an i32, and the variables whose stretch is narrow where the
    // emission stands.
    bool narrowon = false;
    bool quiet = false;         // The loop past the entry test: nothing to report again.
    TypeExpr *i32t = nullptr;
    unordered_map<const VarDef *, pair<string, string>> vforms;
    set<const VarDef *> vnarrow;
    set<int> widelines;
    // A variable that holds a float cast to i64 and nothing else since: the
    // low halves and the flag (Val::low, Val::all32).
    unordered_map<const VarDef *, pair<string, string>> fromfloat;
    // Under GOOSE_SPMD_RANGECHECK: the lanes an arm computed ahead of its
    // condition runs for in the scalar loop, innermost last.
    vector<string> specmask;
    TypeExpr *ST(const VarDef *d) { return vnarrow.count(d) ? i32t : d->type; }

    struct Val {
        Shape sh = SU;
        string s;               // SU: a C value. SL: lane 0's. SV: a vector, or a mask for a bool.
        TypeExpr *t = nullptr;  // The type of s as C has it (SU: what it converts to).
        int64_t stride = 0;
        vector<string> lv;      // SV, a struct: a vector or a mask per leaf.
        bool n32 = false;       // A 64-bit integer whose value fits an i32...
        uint32_t nbits = 0;     // ...given these assumptions of the loop's entry test.
        // An i64 a float was cast to (FromFloat): an i32 vector of its low
        // halves, and a C flag set where every lane's value is an i32's.
        string low, all32;
        bool none() const { return s.empty() && lv.empty(); }
    };

    struct Ctl {
        const Node *node = nullptr;
        bool isloop = false;
        bool masked = false;
        string act;             // A masked loop's lanes still in it; a carried loop's mask.
        string brk, cnt;        // Masks of the lanes a break or return, a continue took.
        string brklbl, cntlbl;  // Where every lane jumps alike.
        bool usedbrk = false, usedcnt = false;
        Val res;                // An inlined body's result.
        bool hasres = false;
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
    string LT(const TypeExpr *t) { return IsBoolT(t) ? MT() : VT(t); }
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
    // A new variable of a leaf's kind.
    string NewL(const TypeExpr *t, const string &init) { return IsBoolT(t) ? NewM(init) : NewV(t, init); }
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
    string Zero(const TypeExpr *t) { return IsBoolT(t) ? MFalse() : cat("gs_vzero(", TN(t), ", ", U, ")"); }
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
    // a where the mask m is set and b elsewhere, of a leaf's type.
    string Sel(const TypeExpr *t, const string &m, const string &a, const string &b) {
        if (IsBoolT(t)) return cat("gs_vmsel(", U, ", ", m, ", ", a, ", ", b, ")");
        return cat("gs_vsel(", TN(t), ", ", U, ", ", m, ", ", a, ", ", b, ")");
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

    // C compiler bug workaround [msvc-add-zero] (test/cc_bugs/README.md).
    // Whether x is a C number literal that is not zero as a float of t's
    // width: what gs_vconst takes. Any other float splat may be a +0.0 the C
    // compiler knows, which the intrinsics layer keeps from MSVC
    // (GS_XFSPLAT_* in runtime_lanes.h), so nothing but such a literal may
    // go through gs_vconst.
    static bool NonZeroLiteral(const string &x, const TypeExpr *t) {
        auto s = x.c_str();
        if (*s == '-') s++;
        if (!isdigit((unsigned char)*s)) return false;
        char *end;
        auto d = strtod(s, &end);
        if (*end == 'f' || *end == 'F') end++;
        if (*end) return false;
        return t->fltstorage == FS_F32 ? (float)d != 0 : d != 0;
    }

    // v as a vector of `want`, converted as C converts a scalar.
    string ToVec(const Val &v, TypeExpr *want) {
        assert(IsNum(want));
        if (v.sh == SU && want->kind == TY_FLT && NonZeroLiteral(v.s, want))
            return cat("gs_vconst(", TN(want), ", ", U, ", (", cg.CT(want, false), ")(", v.s, "))");
        if (v.sh == SU) return cat("gs_vsplat(", TN(want), ", ", U, ", ", Scalar(v.s, want), ")");
        if (v.sh == SL) {
            if (IsInt(want)) return cat("gs_vlin(", TN(want), ", ", U, ", ", v.s, ", ", v.stride, ")");
            // One whose every lane fits an i32 converts from that.
            if (v.n32 && (needs |= v.nbits, true))
                return cat("gs_vconv(i32, ", TN(want), ", ", U, ", gs_vlin(i32, ", U, ", ", v.s, ", ", v.stride,
                           "))");
            // Through i64, which holds every value of the linear's type but a u64's top half.
            if (v.t->intstorage == IS_U64)
                return cat("gs_vconv(u64, ", TN(want), ", ", U, ", gs_vlin(u64, ", U, ", ", v.s, ", ",
                           v.stride, "))");
            return cat("gs_vlin2f(", TN(want), ", ", U, ", (int64_t)(", v.s, "), ", v.stride, ")");
        }
        if (SameT(v.t, want)) return v.s;
        assert(IsNum(v.t));
        // A float cast to i64: its low half is at hand, and it converts back
        // from that where every lane fit one.
        if (!v.low.empty() && v.sh == SV && Wide64(v.t)) {
            if (SameT(want, i32t)) return v.low;
            if (want->kind == TY_FLT) {
                auto x = cg.T();
                L(VT(want), " ", x, ";");
                L("if (", v.all32, ") ", x, " = gs_vconv(i32, ", TN(want), ", ", U, ", ", v.low, "); else ", x,
                  " = gs_vq2f(", TN(want), ", ", U, ", ", v.s, ");");
                return x;
            }
        }
        // A 64-bit integer that fits an i32 converts to a float from one.
        if (want->kind == TY_FLT && Wide64(v.t) && v.n32 && (needs |= v.nbits, true))
            return cat("gs_vconv(i32, ", TN(want), ", ", U, ", gs_vconv(", TN(v.t), ", i32, ", U, ", ", v.s, "))");
        // An i64 to a float: by way of i32 where the lanes allow it.
        if (want->kind == TY_FLT && v.t->kind == TY_INT && v.t->intstorage == IS_I64)
            return cat("gs_vq2f(", TN(want), ", ", U, ", ", v.s, ")");
        return cat("gs_vconv(", TN(v.t), ", ", TN(want), ", ", U, ", ", v.s, ")");
    }
    // v, a bool, as a mask in a variable.
    string ToMask(const Val &v) {
        if (v.sh == SV) return v.s;
        auto u = cg.T();
        L("uint8_t ", u, " = (uint8_t)((", v.s, ") != 0);");
        return NewM(cat("gs_vmsplat(", U, ", ", u, ")"));
    }
    // The one name of a variable that is a number, a bool or linear.
    string &VN(const VarDef *d) {
        auto &v = vname[d];
        if (v.empty()) v.resize(1);
        return v[0];
    }

    // A uniform struct or array value as C text a member can be taken of
    // more than once.
    string AggText(const Val &v) {
        if (SimpleText(v.s)) return v.s;
        auto x = cg.T();
        L(cg.CT(v.t), " ", x, " = ", v.s, ";");
        return x;
    }
    // v, a value of the type t the lanes hold, as a vector or a mask per leaf.
    vector<string> LV(const Val &v, TypeExpr *t) {
        vector<string> r;
        if (IsBoolT(t)) {
            r.push_back(ToMask(v));
            return r;
        }
        if (IsNum(t)) {
            r.push_back(ToVec(v, t));
            return r;
        }
        if (v.sh != SU) return v.lv;
        auto x = AggText(v);
        for (auto &l : Leaves(t))
            r.push_back(IsBoolT(l.t) ? cat("gs_vmsplat(", U, ", ", x, l.path, ")")
                                     : cat("gs_vsplat(", TN(l.t), ", ", U, ", ", x, l.path, ")"));
        return r;
    }
    // A value of type t from its leaves.
    Val FromLV(TypeExpr *t, const vector<string> &x) {
        Val r;
        r.sh = SV;
        r.t = t;
        if (IsLane(t)) r.s = x[0];
        else r.lv = x;
        return r;
    }
    // A new variable per leaf of t, zero: where a construct's value collects.
    Val Fresh(TypeExpr *t) {
        vector<string> x;
        for (auto &l : Leaves(t)) x.push_back(NewL(l.t, Zero(l.t)));
        return FromLV(t, x);
    }
    // v in variables of its own: its value now, whatever is assigned later.
    Val Snap(const Val &v, TypeExpr *t) {
        if (v.sh == SL) return v;
        if (v.sh == SU) {
            auto x = cg.T();
            auto ct = IsBoolT(v.t) ? string("uint8_t") : IsNum(v.t) ? cg.CT(v.t, false) : cg.CT(v.t);
            L(ct, " ", x, " = ", v.s, ";");
            return { SU, x, v.t };
        }
        if (IsLane(t)) {
            // The same value, so what is known of it holds of the copy.
            auto r = v;
            r.s = NewL(v.t, v.s);
            return r;
        }
        auto &ls = Leaves(t);
        vector<string> x;
        for (size_t i = 0; i < ls.size(); i++) x.push_back(NewL(ls[i].t, v.lv[i]));
        return FromLV(t, x);
    }

    // Whether v is an i32 vector, or a 64-bit integer that one can hold.
    bool CanNarrow(const Val &v) { return v.n32 || (v.sh == SV && v.t && SameT(v.t, i32t)); }
    // v as the i32 vector that holds its value, which CanNarrow said it has:
    // what that relies on is the entry test's to check.
    string N32(const Val &v) {
        needs |= v.nbits;
        return ToVec(v, i32t);
    }
    // The type n's value has in the lanes: an i32 for a 64-bit integer that
    // fits one.
    TypeExpr *LaneT(Node *n) {
        auto t = cg.OperandT(n->exprtype);
        return narrowon && !cg.spmdcheck && Wide64(t) && FitsNode(n, needs) ? i32t : t;
    }
    // A value that stays in 64-bit lanes, once per source line.
    void Wider(Line line, const string &what) {
        if (quiet || !narrowon || !widelines.insert(line.line).second) return;
        cg.SpmdNote(loop, cat("64-bit lanes (line ", line.line, "): ", what));
    }
    // Under GOOSE_SPMD_RANGECHECK: the program stops at `line`, as at an
    // index out of bounds and naming the interval, unless v lies in r in
    // every lane of m that the scalar loop would compute it for.
    void CheckRange(const Ast::LaneRange &r, const Val &v, const string &m, Line line) {
        if (v.sh == SL || v.s.empty()) return;
        needs |= r.needs;
        auto loc = cg.DebugLocArgs(line);
        auto lo = CodeGen::IntStr(r.lo), hi = CodeGen::IntStr(r.hi);
        auto on = specmask.empty() ? m : And(m, specmask.back());
        if (v.sh == SU) {
            auto x = cg.T();
            L("int64_t ", x, " = (int64_t)(", v.s, ");");
            L("if (", on.empty() ? string() : cat(Any(on), " && "), "(", x, " < ", lo, " || ", x, " > ", hi,
              ")) gs_idxfail(", lo, ", ", hi, ", ", loc, ");");
            return;
        }
        auto i64 = cg.ast.inttypes[IS_I64];
        auto x = NewV(i64, ToVec(v, i64));
        auto bad = NewM(MOp2("or", Op2("lt", i64, x, cat("gs_vsplat(i64, ", U, ", ", lo, ")")),
                             Op2("gt", i64, x, cat("gs_vsplat(i64, ", U, ", ", hi, ")"))));
        L("if (", Any(And(on, bad)), ") gs_idxfail(", lo, ", ", hi, ", ", loc, ");");
    }
    // The same of a value about to be written to a variable.
    void CheckWrite(const void *key, const Val &v, const string &m, Line line) {
        if (!cg.spmdcheck || !narrowon) return;
        if (auto r = RangeAt(key)) CheckRange(*r, v, m, line);
    }
    // An arm or operand the lanes compute for every lane of m, where the
    // scalar loop computes it for those of `on` only.
    struct Ahead {
        Spmd &s;
        bool pushed = false;
        Ahead(Spmd &s, const string &m, const string &on) : s(s) {
            if (!s.cg.spmdcheck) return;
            auto outer = s.specmask.empty() ? m : s.And(m, s.specmask.back());
            s.specmask.push_back(s.And(outer, on));
            pushed = true;
        }
        ~Ahead() { if (pushed) s.specmask.pop_back(); }
    };

    // name = x in the lanes of m and as it was in the others.
    void Blend(const TypeExpr *t, const string &name, const string &m, const string &x) {
        if (m.empty()) L(name, " = ", x, ";");
        else L(name, " = ", Sel(t, m, x, name), ";");
    }
    // The same for a local declared under the mask dm: under that mask every
    // lane the local exists for is on.
    void Blend(const TypeExpr *t, const string &name, const string &dm, const string &m,
               const string &x) {
        if (m == dm) L(name, " = ", x, ";");
        else Blend(t, name, m, x);
    }
    // res, a construct's value, takes v in the lanes of m.
    void Put(const Val &res, const string &m, const Val &v) {
        if (v.none()) return;   // The arm left: it has no value.
        auto x = LV(v, res.t);
        auto &ls = Leaves(res.t);
        for (size_t i = 0; i < ls.size(); i++)
            Blend(ls[i].t, IsLane(res.t) ? res.s : res.lv[i], m, x[i]);
    }
    // a where the mask cm is set and b elsewhere.
    Val Select(TypeExpr *t, const string &cm, const Val &a, const Val &b) {
        auto x = LV(a, t);
        auto y = LV(b, t);
        auto &ls = Leaves(t);
        vector<string> r;
        for (size_t i = 0; i < ls.size(); i++) r.push_back(NewL(ls[i].t, Sel(ls[i].t, cm, x[i], y[i])));
        return FromLV(t, r);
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
        if (IsLane(t)) L(IsBoolT(t) ? string("uint8_t") : cg.CT(t, false), " ", u, " = 0;");
        else L(cg.CT(t), " ", u, " = {0};");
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
        if (auto id = Is<Ident>(n)) return { SL, VN(id->vdef), id->vdef->type, vars[id->vdef].stride };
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

    // n's value. A 64-bit integer that fits 32 bits says so, and is an i32
    // vector already where the operation that made it could be one.
    Val Gen(Node *n, const string &m) {
        auto v = Gen1(n, m);
        // The type of the value itself: the node's is what it converts to.
        auto nt = v.sh != SU && v.t ? v.t : cg.OperandT(n->exprtype);
        if (!narrowon || v.s.empty() || !(Wide64(nt) || Wide64(cg.OperandT(n->exprtype)))) return v;
        if (cg.spmdcheck)
            if (auto r = RangeAt(n)) CheckRange(*r, v, m, n->line);
        uint32_t bits = 0;
        if (FitsNode(n, bits)) {
            v.n32 = true;
            v.nbits = bits;
            return v;
        }
        // What keeps it wide, where that is this node and not an operand.
        if (v.sh != SV || !Wide64(v.t) || Is<Ident>(n)) return v;
        if (auto c = Is<AsCast>(n)) {
            auto st = cg.OperandT(c->child->exprtype);
            if (st && st->kind == TY_FLT)
                Wider(n->line, cat("a float cast to ", TN(nt), " has no bound: `as i32` keeps it in one register"));
            else if (IsInt(st) && Bits(st) < 64)
                Wider(n->line, cat("a ", TN(st), " as ", TN(nt), " can exceed an i32"));
        } else if (Is<Index>(n) || Is<Dot>(n)) {
            Wider(n->line, cat("a value read from memory as ", TN(nt), ", two registers each"));
        } else if (Is<Call>(n)) {
            Wider(n->line, cat("the ", TN(nt), " a call returns has no bound"));
        } else if (auto b = Is<Binary>(n)) {
            uint32_t acc = 0;
            if (FitsNode(b->left, acc) && FitsNode(b->right, acc))
                Wider(n->line, cat("the result of `", TName(b->op), "` on values that fit 32 bits may not fit them"));
        }
        return v;
    }

    Val Gen1(Node *n, const string &m) {
        if (Uni(n)) return GenUni(n, m);
        switch (n->nkind) {
            case NK_Ident: {
                auto id = static_cast<Ident *>(n);
                auto d = id->vdef;
                if (d == elemref || aliasof.count(d)) return Load(Resolve(n, m), m);
                auto &v = vars[d];
                if (v.shape == SL) return { SL, VN(d), d->type, v.stride };
                if (IsLane(d->type)) {
                    Val r { SV, VN(d), ST(d) };
                    if (auto ff = fromfloat.find(d); ff != fromfloat.end() && !vnarrow.count(d)) {
                        r.low = ff->second.first;
                        r.all32 = ff->second.second;
                    }
                    return r;
                }
                return FromLV(d->type, vname[d]);
            }
            case NK_Unary: return GenUnary(static_cast<Unary *>(n), m);
            case NK_Binary: return GenBinary(static_cast<Binary *>(n), m);
            case NK_AsCast: return GenCast(static_cast<AsCast *>(n), m);
            case NK_Index: return Load(Resolve(n, m), m);
            case NK_Dot: return GenDot(static_cast<Dot *>(n), m);
            case NK_StructLit: return GenStructLit(static_cast<StructLit *>(n), m);
            case NK_Call: return GenCall(static_cast<Call *>(n), m);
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
        if (u->op == T_BITAND) return Gen(u->child, m);   // `&x` where x's value is wanted.
        auto c = Gen(u->child, m);
        auto ot = cg.OperandT(u->child->exprtype);
        if (IsAgg(ot)) {
            auto x = LV(c, ot);
            auto &ls = Leaves(ot);
            vector<string> r;
            for (size_t i = 0; i < ls.size(); i++) r.push_back(NewV(ls[i].t, Op1("neg", ls[i].t, x[i])));
            return FromLV(ot, r);
        }
        if (u->op == T_NOT) return { SV, NewM(MOp1("not", ToMask(c))), cg.ast.booltype };
        if (u->op == T_MINUS) {
            // The low half of -x is that of x's negated.
            if (narrowon && !cg.spmdcheck && Wide64(ot) && FitsNode(u, needs))
                return { SV, NewV(i32t, Op1("neg", i32t, ToVec(c, i32t))), i32t };
            return { SV, NewV(ot, Op1("neg", ot, ToVec(c, ot))), ot };
        }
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
                auto lm = NewM(cat("gs_vmsplat(", U, ", ", lu, ")"));
                Ahead ahead(*this, m, cg.spmdcheck ? (isand ? lm : NewM(MOp1("not", lm))) : string());
                auto r = Gen(b->right, m);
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
        // The right operand may write the bool the left operand names.
        auto lm = NewM(ToMask(l));
        if (spec) {
            Ahead ahead(*this, m, cg.spmdcheck ? (isand ? lm : NewM(MOp1("not", lm))) : string());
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
        auto lt = cg.OperandT(b->left->exprtype), rt = cg.OperandT(b->right->exprtype);
        if (IsAgg(lt) || IsAgg(rt)) {
            // The left operand's value as it is before the right one runs.
            auto l = Gen(b->left, m);
            if (!Spec(b->right)) l = Snap(l, lt);
            auto r = Gen(b->right, m);
            if (op == T_EQ || op == T_NEQ) {
                auto la = LV(l, lt);
                auto ra = LV(r, rt);
                auto &ls = Leaves(lt);
                string acc;
                for (size_t i = 0; i < ls.size(); i++) {
                    auto e = IsBoolT(ls[i].t) ? MOp1("not", MOp2("xor", la[i], ra[i]))
                                              : Op2("eq", ls[i].t, la[i], ra[i]);
                    acc = NewM(acc.empty() ? e : MOp2("and", acc, e));
                }
                return { SV, op == T_NEQ ? NewM(MOp1("not", acc)) : acc, cg.ast.booltype };
            }
            return ArithVal(op, IsAgg(lt) ? lt : rt, l, lt, r, rt, b->right, DivisorKind(b), m, b->line);
        }
        auto isbool = IsBoolT(lt);
        auto l = Gen(b->left, m);
        if (narrowon && !cg.spmdcheck && Wide64(lt)) return GenBinary64(b, l, m);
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
        return { SV, Arith(op, lt, lx, r, b->right, DivisorKind(b), m, b->line), lt };
    }

    // A comparison or an operation of 64-bit integers, in 32-bit lanes where
    // the values allow it. The low half of a sum, a difference, a product, a
    // bit operation or a left shift comes from the low halves of its
    // operands, so a result that fits is computed from those whatever the
    // operands hold; a comparison, a right shift, a quotient and a remainder
    // need operands that fit themselves.
    Val GenBinary64(Binary *b, Val l, const string &m) {
        auto op = b->op;
        auto lt = cg.OperandT(b->left->exprtype);
        // The left operand as it is before the right one runs.
        if (!Spec(b->right)) {
            auto keep = CanNarrow(l) ? i32t : lt;
            l = { SV, NewV(keep, keep == i32t ? N32(l) : ToVec(l, keep)), keep };
        }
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
        auto both = CanNarrow(l) && CanNarrow(r);
        if (cmp) {
            auto t = both ? i32t : lt;
            auto a = both ? N32(l) : ToVec(l, t);
            auto c = both ? N32(r) : ToVec(r, t);
            return { SV, NewM(Op2(cmp, t, a, c)), cg.ast.booltype };
        }
        if (op != T_MOD && !OpName(op))
            cg.Fail(b->line, "internal: the lane lowering met an operator it did not classify");
        uint32_t bits = 0;
        if (FitsNode(b, bits)) {
            if (Narrow32(op, b->right, false)) {
                needs |= bits;
                return { SV, Arith(op, i32t, ToVec(l, i32t), r, b->right, DivisorKind(b), m, b->line), i32t };
            }
            if (both && Narrow32(op, b->right, true)) {
                needs |= bits | r.nbits;
                return { SV, Arith(op, i32t, N32(l), r, b->right, DivisorKind(b), m, b->line), i32t };
            }
        }
        return { SV, Arith(op, lt, ToVec(l, lt), r, b->right, DivisorKind(b), m, b->line), lt };
    }
    // Whether `op`, whose result fits an i32, computes it from i32 operands:
    // from their low halves, or from operands that fit as well (`both`).
    static bool Narrow32(TType op, Node *right, bool both) {
        auto lit = Is<IntLit>(right);
        auto count = lit && !lit->uns && lit->val >= 0 && lit->val < 32;
        auto pow2 = lit && !lit->uns && lit->val > 0 && lit->val <= (int64_t(1) << 30) &&
                    !(lit->val & (lit->val - 1));
        switch (op) {
            case T_PLUS: case T_PLUSEQ: case T_MINUS: case T_MINUSEQ: case T_MUL: case T_MULEQ:
            case T_BITAND: case T_ANDEQ: case T_BITOR: case T_OREQ: case T_XOR: case T_XOREQ:
                return true;
            case T_SHL: case T_SHLEQ: return count;
            case T_SHR: case T_SHREQ: return count && both;
            case T_MOD: case T_MODEQ: return pow2 || both;
            case T_DIV: case T_DIVEQ: return both;
            default: return false;
        }
    }

    Val GenCast(AsCast *c, const string &m) {
        if (ShapeOf(c) == SL) return GenLin(c);
        auto v = Gen(c->child, m);
        auto tt = c->totype;
        auto st = v.sh == SU ? cg.OperandT(c->child->exprtype) : v.t;
        // A float to an integer wraps as `as` defines it (§6.3); the rest
        // convert as C does.
        if (IsInt(tt) && st->kind == TY_FLT) {
            auto f = NewV(st, ToVec(v, st));
            if (!narrowon || cg.spmdcheck || tt->intstorage != IS_I64)
                return { SV, NewV(tt, cat("gs_vf2i(", TN(st), ", ", TN(tt), ", ", U, ", ", f, ")")), tt };
            // To an i64 in a loop of a narrower unit: one test of whether
            // every lane's float lies in an i32's range, where the hardware
            // converts it and the i64 is that i32 widened; the i64 as `as`
            // defines it otherwise, and its low halves, which are the float
            // as an i32 (§6.3). What reads the value takes the form it
            // needs (Val::low, Val::all32).
            Val r { SV, cg.T(), tt };
            r.low = cg.T();
            r.all32 = cg.T();
            auto lo = cat("gs_vconst(", TN(st), ", ", U, ", -2147483648.0)");
            auto hi = cat("gs_vconst(", TN(st), ", ", U, ", 2147483648.0)");
            auto in = MOp2("and", Op2("ge", st, f, lo), Op2("lt", st, f, hi));
            L("int ", r.all32, " = !", Any(MOp1("not", in)), ";");
            L(VT(i32t), " ", r.low, ";");
            L(VT(tt), " ", r.s, ";");
            L("if (", r.all32, ") {");
            L("    ", r.low, " = gs_vconv(", TN(st), ", i32, ", U, ", ", f, ");");
            L("    ", r.s, " = gs_vconv(i32, ", TN(tt), ", ", U, ", ", r.low, ");");
            L("} else {");
            L("    ", r.s, " = gs_vf2i(", TN(st), ", ", TN(tt), ", ", U, ", ", f, ");");
            L("    ", r.low, " = gs_vconv(", TN(tt), ", i32, ", U, ", ", r.s, ");");
            L("}");
            return r;
        }
        if (narrowon && !cg.spmdcheck && IsInt(st)) {
            // A 64-bit integer that fits an i32 converts to a float as one,
            // and a conversion to a 64-bit integer that fits stays one.
            if (tt->kind == TY_FLT && v.sh == SV && Wide64(v.t) && v.n32) v = { SV, NewV(i32t, N32(v)), i32t };
            if (Wide64(tt) && FitsNode(c, needs)) return { SV, NewV(i32t, ToVec(v, i32t)), i32t };
        }
        return { SV, NewV(tt, ToVec(v, tt)), tt };
    }

    // A field: of a place, read where it lies; of any other value, its leaves.
    Val GenDot(Dot *d, const string &m) {
        if (RootOf(d).k != Root::VALUE) return Load(Resolve(d, m), m);
        auto o = Gen(d->obj, m);
        auto ot = cg.OperandT(d->obj->exprtype);
        auto si = cg.SI(ot);
        // The field's own type: the node's may be one it converts to.
        auto ft = si->ftypes[(size_t)d->fieldidx];
        if (o.sh == SU)
            return { SU, cat(AggText(o), ".", cg.Sanitize(si->st->fields[(size_t)d->fieldidx].name)), ft };
        auto fl = FieldLeaves(ot, d->fieldidx);
        return FromLV(ft, vector<string>(o.lv.begin() + fl.first, o.lv.begin() + fl.first + fl.second));
    }

    // A struct of its fields' values, each initializer run in the order written.
    Val GenStructLit(StructLit *sl, const string &m) {
        auto t = cg.OperandT(sl->exprtype);
        auto si = cg.SI(t);
        auto &ls = Leaves(t);
        vector<string> r(ls.size());
        for (size_t k = 0; k < sl->inits.size(); k++) {
            auto f = sl->fieldindices[k];
            auto fl = FieldLeaves(t, f);
            auto v = Gen(sl->inits[k].val, m);
            auto x = LV(v, si->ftypes[(size_t)f]);
            // What a later initializer runs may change what this one read.
            auto later = false;
            for (auto j = k + 1; j < sl->inits.size(); j++) later = later || !Spec(sl->inits[j].val);
            for (auto i = 0; i < fl.second; i++) {
                auto lt = ls[(size_t)(fl.first + i)].t;
                r[(size_t)(fl.first + i)] = later ? NewL(lt, x[(size_t)i]) : x[(size_t)i];
            }
        }
        return FromLV(t, r);
    }

    // A call of a pure extern: the lane operation where it has one, and
    // otherwise the C function once for each lane that is on.
    Val GenCall(Call *c, const string &m) {
        auto lf = LaneFnOf(c);
        if (lf == LF_NONE) cg.Fail(c->line, "internal: the lane lowering met a call it did not classify");
        auto sp = c->spec;
        auto an = c->ArgNodes();
        auto rt = sp->rets[0];
        if (lf != LF_CALL) {
            auto at = sp->argtypes[0];
            auto a = Gen(an[0], m);
            auto x = ToVec(a, at);
            if (lf == LF_CAST)
                return { SV, NewV(rt, cat("gs_vcast(", TN(at), ", ", TN(rt), ", ", U, ", ", x, ")")), rt };
            auto op = lf == LF_SQRT ? "sqrt" : lf == LF_ABS ? "abs" : lf == LF_FLOOR ? "floor"
                      : lf == LF_CEIL ? "ceil" : "trunc";
            return { SV, NewV(rt, Op1(op, rt, x)), rt };
        }
        if (std::find(cg.usedexterns.begin(), cg.usedexterns.end(), sp) == cg.usedexterns.end())
            cg.usedexterns.push_back(sp);
        cg.SpmdNote(loop, cat("a call per lane (line ", c->line.line, "): `", sp->sf->name,
                              "` is an extern fn the lanes have no operation for"));
        // Each argument's value as it is before a later one runs.
        vector<string> av;
        for (size_t i = 0; i < an.size(); i++) {
            auto a = Gen(an[i], m);
            auto x = LV(a, sp->argtypes[i]);
            av.push_back(NewL(sp->argtypes[i], x[0]));
        }
        auto res = NewL(rt, Zero(rt));
        auto l = cg.T();
        auto call = cat(sp->sf->cname, "(");
        for (size_t i = 0; i < av.size(); i++) Append(call, i ? ", " : "", Get(sp->argtypes[i], av[i], l));
        call += ")";
        auto set = IsBoolT(rt) ? cat("gs_vmset(", U, ", ", res, ", ", l, ", ", call, ");")
                               : cat("gs_vset(", TN(rt), ", ", U, ", ", res, ", ", l, ", ", call, ");");
        L("for (int ", l, " = 0; ", l, " < GS_VW(", U, "); ", l, "++)");
        L("    ", m.empty() ? set : cat("if (gs_vmget(", U, ", ", m, ", ", l, ")) ", set));
        return { SV, res, rt };
    }
    // Lane l of a leaf's vector or mask as a C value, and the statement that sets it.
    string Get(const TypeExpr *t, const string &v, const string &l) {
        return IsBoolT(t) ? cat("(uint8_t)gs_vmget(", U, ", ", v, ", ", l, ")")
                          : cat("gs_vget(", TN(t), ", ", U, ", ", v, ", ", l, ")");
    }
    void Set(const TypeExpr *t, const string &v, const string &l, const string &x) {
        if (IsBoolT(t)) L("gs_vmset(", U, ", ", v, ", ", l, ", ", x, ");");
        else L("gs_vset(", TN(t), ", ", U, ", ", v, ", ", l, ", ", x, ");");
    }

    // ------------------------------------------------------------------
    // Places: where a value lies that the body reads or writes in place.

    struct Pl {
        enum Kind : uint8_t { LOCAL, MEM, GATHER } k = LOCAL;
        TypeExpr *t = nullptr;      // The type of what it names.
        // LOCAL: the leaves from `first` on of a varying local of the body,
        // of the element `at` where the local is an array.
        const VarDef *d = nullptr;
        int first = 0;
        string at;
        // MEM: elements of an array in memory, of which p points at element
        // 0 of n; lane 0's is element b. GATHER: lane l's is the element the
        // index vector ix, of integer type it, gives it. `path` is the C
        // members from an element to what is named.
        string p, n, b, ix;
        TypeExpr *elem = nullptr, *it = nullptr;
        string path;
        // The marked loop's own elements: every lane's is in the sequence,
        // and no other iteration's code reads or writes it.
        bool own = false;
        bool lut16 = false;  // Byte indices into a fixed array of 16 bytes.
    };

    string LeafName(const Pl &pl, size_t i) {
        auto &n = vname[pl.d][(size_t)pl.first + i];
        return pl.at.empty() ? n : cat(n, "[", pl.at, "]");
    }

    Pl Resolve(Node *n, const string &m) {
        if (auto id = Is<Ident>(n)) {
            auto d = id->vdef;
            Pl pl;
            if (d == elemref) {
                pl.k = Pl::MEM;
                pl.t = pl.elem = seqelem;
                pl.p = seqp;
                pl.n = seqn;
                pl.b = ctr;
                pl.own = true;
                return pl;
            }
            auto al = aliasof.find(d);
            if (al != aliasof.end()) return Resolve(al->second, m);
            pl.d = d;
            pl.t = ST(d);
            return pl;
        }
        if (auto d = Is<Dot>(n)) {
            auto pl = Resolve(d->obj, m);
            auto si = cg.SI(pl.t);
            if (pl.k == Pl::LOCAL) pl.first += FieldLeaves(pl.t, d->fieldidx).first;
            else Append(pl.path, ".", cg.Sanitize(si->st->fields[(size_t)d->fieldidx].name));
            pl.t = si->ftypes[(size_t)d->fieldidx];
            return pl;
        }
        auto ix = Is<Index>(n);
        if (!ix) cg.Fail(n->line, "internal: the lane lowering met a place it did not classify");
        if (!ArrLocal(ix)) return MemPlace(ix, m);
        // An element of an array local: the index is the same in every lane.
        auto pl = Resolve(ix->obj, m);
        auto len = cg.ArrSize(pl.t->arr);
        pl.t = pl.t->arr->sub;
        auto iv = Gen(ix->idx, m);
        auto lit = Is<IntLit>(ix->idx);
        if (lit && !lit->uns && lit->val >= 0 && lit->val < len) {
            pl.at = cat(lit->val);
            return pl;
        }
        pl.at = cg.T();
        L("int64_t ", pl.at, " = (int64_t)(", iv.s, ");");
        if (!ix->nobc || cg.spmdcheck)
            L("if (", m.empty() ? string() : cat(Any(m), " && "), "(uint64_t)", pl.at, " >= (uint64_t)", len,
              ") gs_idxfail(", pl.at, ", ", len, ", ", cg.LocArgs(ix->line, AB_INDEX), ");");
        // Where no lane is on, the index may be anything: element 0 then,
        // which a blend under an empty mask leaves as it is.
        if (!m.empty()) L("if ((uint64_t)", pl.at, " >= (uint64_t)", len, ") ", pl.at, " = 0;");
        return pl;
    }

    // Register-width-specific instructions. The generated C already runs
    // at the corresponding SIMD target inside each dispatched version.
    // The 128-bit baseline and non-x86 targets retain the ordinary gather.
    void EmitByteLookup16() {
        if (cg.spmdlut16) return;
        cg.spmdlut16 = true;
        Append(cg.protos, R"GS(
#if GS_SPMD
#if defined(__x86_64__) || defined(_M_X64)
#include <immintrin.h>
/* The intrinsic backend's byte vectors already are __m256i / __m512i.
   Native MSVC does not allow C casts to these aggregate types. Only
   the vector-extension backend needs to reinterpret the register. */
#if GS_SPMD_INTRIN
#define GS_VLUT16_AS(T, x) (x)
#else
#define GS_VLUT16_AS(T, x) ((T)(x))
#endif
#define GS_VLUT16_256(p, n, i, m) \
    GS_VLUT16_AS(GS_V(u8, 8), _mm256_shuffle_epi8(_mm256_broadcastsi128_si256( \
        _mm_loadu_si128((const __m128i *)(const void *)(p))), GS_VLUT16_AS(__m256i, i)))
#define GS_VLUT16_512(p, n, i, m) \
    GS_VLUT16_AS(GS_V(u8, 8), _mm512_shuffle_epi8(_mm512_broadcast_i32x4( \
        _mm_loadu_si128((const __m128i *)(const void *)(p))), GS_VLUT16_AS(__m512i, i)))
#define GS_VLUT16_128(p, n, i, m) gs_vgather(u8, 8, p, n, u8, i, m)
#define gs_vlut16(p, n, i, m) GS_CAT(GS_VLUT16_, GS_VBITS)(p, n, i, m)
#else
#define gs_vlut16(p, n, i, m) gs_vgather(u8, 8, p, n, u8, i, m)
#endif
#endif
)GS");
    }

    // Elements of an array in memory: a pointer to element 0 and the length,
    // then the index and the bounds check BCE kept, as the scalar code
    // orders them.
    Pl MemPlace(Index *ix, const string &m) {
        auto lv = cg.GenLoc(ix->obj);
        if (lv.t->kind == TY_REF) cg.DerefLoc(lv);
        auto v = cg.ArrayView(lv);
        Pl pl;
        pl.k = Pl::MEM;
        pl.t = pl.elem = v.elem;
        auto ect = cg.CT(v.elem);
        pl.p = cg.T();
        L(ect, " *", pl.p, " = ", v.typedelems ? v.elems : cat("(", ect, " *)(", v.elems, ")"), ";");
        pl.n = cg.T();
        L("int64_t ", pl.n, " = ", v.len, ";");
        if (ShapeOf(ix->idx) == SL && Stride(ix->idx) == 1) {
            auto iv = GenLin(ix->idx);
            pl.b = cg.T();
            L("int64_t ", pl.b, " = (int64_t)(", iv.s, ");");
            if (!ix->nobc || cg.spmdcheck) {
                if (m.empty()) L("gs_vidxlin(", U, ", ", pl.b, ", ", pl.n, ", ", cg.LocArgs(ix->line, AB_INDEX), ");");
                else L("gs_vidxlin_m(", U, ", ", pl.b, ", ", pl.n, ", ", m, ", ", cg.LocArgs(ix->line, AB_INDEX), ");");
            }
            return pl;
        }
        // Any other index: a gather, each lane its own element. The index
        // at the type its vector has: an i32's stays one register of a
        // 32-bit unit, and so does a 64-bit one whose values fit an i32.
        pl.k = Pl::GATHER;
        auto iv = Gen(ix->idx, m);
        if (iv.n32 && (iv.sh != SV || Wide64(iv.t))) {
            pl.it = i32t;
            needs |= iv.nbits;
        } else {
            pl.it = iv.sh == SV && IsInt(iv.t) ? iv.t : cg.OperandT(ix->idx->exprtype);
            if (narrowon && Wide64(pl.it) && iv.sh != SV)
                Wider(ix->idx->line, "an index with no 32-bit bound");
        }
        pl.ix = NewV(pl.it, ToVec(iv, pl.it));
        // A shuffle reads only the 16 bytes of this fixed array. The check below,
        // or the proof that removed it, keeps every active lane in range.
        auto u8t = cg.ast.inttypes[IS_U8];
        pl.lut16 = unit == 8 && SameT(pl.it, u8t) && SameT(v.elem, u8t) &&
                   IsArrayKind(lv.t, A_FIXED) && cg.ArrSize(lv.t->arr) == 16;
        if (pl.lut16) EmitByteLookup16();
        // The check BCE kept; under GOOSE_SPMD_RANGECHECK, every one.
        if (!ix->nobc || cg.spmdcheck)
            L("gs_vidx(", TN(pl.it), ", ", U, ", ", pl.ix, ", ", pl.n, ", ", All(m), ", ", cg.LocArgs(ix->line, AB_INDEX), ");");
        // The gather instructions' declarations, once per program.
        if (!cg.spmdgather) {
            cg.spmdgather = true;
            Append(cg.protos, "#if GS_SPMD && GS_VGATHER_NATIVE\n#include <immintrin.h>\n#endif\n");
        }
        return pl;
    }

    // The value at a place, for the lanes of m.
    Val Load(const Pl &pl, const string &m) {
        auto &ls = Leaves(pl.t);
        vector<string> xs;
        if (pl.k == Pl::LOCAL) {
            for (size_t i = 0; i < ls.size(); i++) xs.push_back(LeafName(pl, i));
            return FromLV(pl.t, xs);
        }
        auto ect = cg.CT(pl.elem);
        for (auto &lf : ls) {
            auto mt = MemT(lf.t);
            auto path = pl.path + lf.path;
            auto so = path.empty() ? string()
                                   : cat("sizeof(", ect, "), offsetof(", ect, ", ", path.substr(1), ")");
            string x;
            if (pl.k == Pl::GATHER && pl.lut16)
                x = cat("gs_vlut16(", pl.p, ", ", pl.n, ", ", pl.ix, ", ", All(m), ")");
            else if (pl.k == Pl::GATHER)
                x = path.empty() ? cat("gs_vgather(", TN(mt), ", ", U, ", ", pl.p, ", ", pl.n, ", ", TN(pl.it),
                                       ", ", pl.ix, ", ", All(m), ")")
                                 : cat("gs_vgatherf(", TN(mt), ", ", U, ", ", pl.p, ", ", pl.n, ", ", so, ", ",
                                       TN(pl.it), ", ", pl.ix, ", ", All(m), ")");
            else if (path.empty())
                x = m.empty() || pl.own ? cat("gs_vload(", TN(mt), ", ", U, ", ", pl.p, " + ", pl.b, ")")
                                        : cat("gs_vload_m(", TN(mt), ", ", U, ", ", pl.p, ", ", pl.b, ", ",
                                              pl.n, ", ", m, ")");
            else
                x = m.empty() || pl.own ? cat("gs_vloadf(", TN(mt), ", ", U, ", ", pl.p, ", ", so, ", ", pl.b, ")")
                                        : cat("gs_vloadf_m(", TN(mt), ", ", U, ", ", pl.p, ", ", so, ", ", pl.b,
                                              ", ", pl.n, ", ", m, ")");
            auto v = NewV(mt, x);
            xs.push_back(IsBoolT(lf.t) ? NewM(cat("gs_vi2m(u8, ", U, ", ", v, ")")) : v);
        }
        return FromLV(pl.t, xs);
    }

    // The place takes v in the lanes of m.
    void Store(const Pl &pl, const string &m, const Val &v) {
        auto &ls = Leaves(pl.t);
        auto x = LV(v, pl.t);
        if (pl.k == Pl::LOCAL) {
            // A value read from the variable itself is whole before a leaf
            // of it changes.
            if (ls.size() > 1 && !phi)
                for (size_t i = 0; i < ls.size(); i++) x[i] = NewL(ls[i].t, x[i]);
            for (size_t i = 0; i < ls.size(); i++) {
                if (pl.at.empty()) SetLeaf(pl.d, (size_t)pl.first + i, ls[i].t, m, x[i]);
                else Blend(ls[i].t, LeafName(pl, i), vdeclm[pl.d], m, x[i]);
            }
            return;
        }
        if (pl.k != Pl::MEM) cg.Fail(Line {}, "internal: the lane lowering stores to a gather");
        auto ect = cg.CT(pl.elem);
        for (size_t i = 0; i < ls.size(); i++) {
            auto mt = MemT(ls[i].t);
            if (IsBoolT(ls[i].t)) x[i] = cat("gs_vm2i(u8, ", U, ", ", x[i], ")");
            if (ls.size() > 1) x[i] = NewV(mt, x[i]);
        }
        for (size_t i = 0; i < ls.size(); i++) {
            auto mt = MemT(ls[i].t);
            auto path = pl.path + ls[i].path;
            if (path.empty()) {
                if (m.empty()) L("gs_vstore(", TN(mt), ", ", U, ", ", pl.p, " + ", pl.b, ", ", x[i], ");");
                else L("gs_vstore_m(", TN(mt), ", ", U, ", ", pl.p, ", ", pl.b, ", ", pl.n, ", ", m, ", ", x[i], ");");
                continue;
            }
            auto so = cat("sizeof(", ect, "), offsetof(", ect, ", ", path.substr(1), ")");
            if (m.empty()) {
                L("gs_vstoref(", TN(mt), ", ", U, ", ", pl.p, ", ", so, ", ", pl.b, ", ", x[i], ");");
            } else if (pl.own) {
                // The lanes that are off take back what they hold: the
                // elements are the vector's own iterations'.
                auto old = NewV(mt, cat("gs_vloadf(", TN(mt), ", ", U, ", ", pl.p, ", ", so, ", ", pl.b, ")"));
                L("gs_vstoref(", TN(mt), ", ", U, ", ", pl.p, ", ", so, ", ", pl.b, ", ", Sel(mt, m, x[i], old), ");");
            } else {
                L("gs_vstoref_m(", TN(mt), ", ", U, ", ", pl.p, ", ", so, ", ", pl.b, ", ", m, ", ", x[i], ");");
            }
        }
    }

    // An integer / or % of a by r (§6.2). A divisor that is the same in
    // every lane is tested once, where a lane is on, and divides as one
    // vector operation; one that differs divides lane by lane, as the scalar
    // operation does and checks.
    string IntDiv(bool div, TypeExpr *lt, const string &ax, const Val &r, Node *divisor, DivKind kind,
                  const string &m, Line line) {
        auto tn = TN(lt);
        // The Euclidean remainder by a power of two is the low bits.
        if (auto lit = Is<IntLit>(divisor); lit && !div && !lit->uns && lit->val > 0 &&
                                            (lit->val & (lit->val - 1)) == 0)
            return NewV(lt, Op2("and", lt, ax, cat("gs_vsplat(", tn, ", ", U, ", ", CodeGen::IntStr(lit->val - 1), ")")));
        auto loc = kind != DIV_CHECKED || SafeLit(divisor) ? cg.DebugLocArgs(line)
                                                           : cg.LocArgs(line, AB_DIVISION);
        if (r.sh != SU)
            return NewV(lt, cat(div ? "gs_vdivl(" : "gs_vmodl(", tn, ", ", U, ", ", ax, ", ", ToVec(r, lt),
                                ", ", All(m), ", ", loc, ")"));
        auto ct = cg.CT(lt, false);
        auto d = cg.T();
        L(ct, " ", d, " = (", ct, ")(", r.s, ");");
        auto a = NewV(lt, ax);
        auto kx = cat(div ? "gs_vdivk(" : "gs_vmodk(", tn, ", ", U, ", ", a, ", ", d, ")");
        if (kind == DIV_PLAIN && (m.empty() || SafeLit(divisor))) return NewV(lt, kx);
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
    string Arith(TType op, TypeExpr *t, const string &a, const Val &r, Node *rnode, DivKind kind,
                 const string &m, Line line) {
        auto div = op == T_DIV || op == T_DIVEQ, mod = op == T_MOD || op == T_MODEQ;
        if ((div || mod) && IsInt(t)) return IntDiv(div, t, a, r, rnode, kind, m, line);
        if (mod) return NewV(t, Op2("fmod", t, a, ToVec(r, t)));
        return NewV(t, Op2(OpName(op), t, a, ToVec(r, t)));
    }
    // l op r at t: a number, or a struct of numbers member by member, an
    // operand that is a number taken for every member (§6.1). lt and rt are
    // the operands' types.
    Val ArithVal(TType op, TypeExpr *t, const Val &l, TypeExpr *lt, const Val &r, TypeExpr *rt,
                 Node *rnode, DivKind kind, const string &m, Line line) {
        if (IsLane(t)) {
            auto a = ToVec(l, t);
            return { SV, Arith(op, t, a, r, rnode, kind, m, line), t };
        }
        auto &ls = Leaves(t);
        vector<string> la, ra, res;
        if (IsAgg(lt)) la = LV(l, lt);
        if (IsAgg(rt)) ra = LV(r, rt);
        // A number on the left, once per type of member.
        vector<pair<TypeExpr *, string>> lsame;
        for (size_t i = 0; i < ls.size(); i++) {
            auto lf = ls[i].t;
            string a;
            if (!la.empty()) {
                a = la[i];
            } else {
                for (auto &p : lsame)
                    if (SameT(p.first, lf)) a = p.second;
                if (a.empty()) {
                    a = NewV(lf, ToVec(l, lf));
                    lsame.push_back({ lf, a });
                }
            }
            if (ra.empty()) {
                res.push_back(Arith(op, lf, a, r, rnode, kind, m, line));
            } else {
                Val rv { SV, ra[i], lf };
                res.push_back(Arith(op, lf, a, rv, nullptr, DIV_CHECKED, m, line));
            }
        }
        return FromLV(t, res);
    }

    // ------------------------------------------------------------------
    // Statements. Each returns the mask what follows it runs under.

    // A place a store reaches whatever the mask: a variable, a field of one,
    // or an element whose index needs nothing run.
    bool SpecPlace(Node *l) {
        if (PlainPath(l)) return true;
        if (auto d = Is<Dot>(l)) return d->IsField() && SpecPlace(d->obj);
        if (auto ix = Is<Index>(l)) return PlainPath(ix->obj) && Spec(ix->idx);
        return false;
    }
    static bool SpecAssign(Spmd &s, Node *n) {
        if (auto a = Is<Assign>(n))
            return a->op != T_DOTASSIGN && a->op != T_DIVEQ && a->op != T_MODEQ && s.Spec(a->rhs) &&
                   s.SpecPlace(a->lval);
        if (auto i = Is<IncDec>(n)) return s.SpecPlace(i->lval);
        return false;
    }
    // A break, a continue, or a return of a value that costs nothing to
    // compute: its lanes joining a mask, and a blend.
    bool LightJump(Node *s) {
        if (s->nkind == NK_Break || s->nkind == NK_Continue) return true;
        if (auto r = Is<Return>(s)) return r->vals.empty() || Spec(r->vals[0]);
        return false;
    }
    // An arm of blends and nothing else, and cheap: less to run for no lane
    // than to branch around.
    bool Light(Node *a) {
        if (!a) return true;
        if (cg.spmdguard) return false;
        return LightArm(a) && Cost(a) <= LIGHTCOST;
    }
    bool LightArm(Node *a) {
        if (auto b = Is<Block>(a)) {
            if (b->stmts.size() > 8) return false;
            for (auto s : b->stmts) {
                if (perlane.count(s)) return false;
                if (s == b->stmts.back() && !b->tail && LightJump(s)) break;
                auto it = diverts.find(s);
                if (it != diverts.end() && !it->second.empty()) return false;
                if (!SpecDecl(s) && !SpecAssign(*this, s)) return false;
            }
            return !b->tail || Spec(b->tail) || SpecAssign(*this, b->tail) || LightJump(b->tail);
        }
        if (auto f = Is<IfExpr>(a)) return Spec(f->cond) && LightArm(f->thenb) && (!f->elseb || LightArm(f->elseb));
        return Spec(a) || SpecAssign(*this, a);
    }
    // A variable of the body or a field of one: what an arm of a Merge
    // assigns under a name of its own.
    bool MergePlace(Node *l) {
        if (!PlainPath(l)) return false;
        auto r = RootOf(l);
        return r.k == Root::LOCAL && !IsArr(r.d->type);
    }
    // An arm of assignments to locals and nothing else, an `if` of such arms
    // on a varying condition included: what Merge computes for every lane.
    bool PureStmt(Node *s, int &n) {
        if (++n > 12 || perlane.count(s)) return false;
        if (SpecDecl(s)) return true;
        if (auto a = Is<Assign>(s)) return SpecAssign(*this, s) && MergePlace(a->lval);
        if (auto i = Is<IncDec>(s)) return MergePlace(i->lval);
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
        if (cg.spmdguard || !PureArm(f->thenb, n) || (f->elseb && !PureArm(f->elseb, n))) return false;
        return Cost(f->thenb) + Cost(f->elseb) <= LIGHTCOST + LIGHTCOST / 2;
    }
    // An arm that is a value and the declarations it reads.
    bool LightValue(Node *a) {
        if (Cost(a) > LIGHTCOST) return false;
        if (auto b = Is<Block>(a)) return SpecBlock(b);
        return Spec(a);
    }

    // A statement that is the same for every lane. Under a mask it runs
    // only where a lane is on, unless it is a declaration or an assignment
    // to a variable that nothing in can fail: an element's index, say, may
    // be anything where no lane is on.
    void UniStmt(Node *s, const string &m) {
        auto free = m.empty() || SpecDecl(s);
        if (!free && SpecAssign(*this, s)) {
            auto a = Is<Assign>(s);
            auto i = Is<IncDec>(s);
            free = PlainPath(a ? a->lval : i->lval);
        }
        if (free) {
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

    static string LeafSuffix(const string &path) {
        auto s = path;
        for (auto &c : s)
            if (c == '.') c = '_';
        return s;
    }

    void Decl(VarDecl *vd, const string &m) {
        auto d = vd->defs[0];
        auto init = vd->inits.empty() ? nullptr : vd->inits[0];
        if (aliasof.count(d)) return;    // Another name of a place: nothing of it exists.
        if (vars[d].shape == SL) {
            auto lin = GenLin(init);
            vname[d] = { lin.s };
            return;
        }
        auto base = cat(cg.Sanitize(d->name), "_v");
        if (IsArr(d->type)) {
            DeclArr(d, init, base, m);
            return;
        }
        auto &dv = vars[d];
        if (narrowon && dv.nar && !dv.stretches.empty() && !wideonly.count(d)) {
            // A 64-bit integer with stretches: a vector as wide as declared
            // and an i32 one, each where a stretch of its kind exists.
            auto anyn = false, anyw = false;
            for (auto &st : dv.stretches) (st.narrow ? anyn : anyw) = true;
            auto n0 = dv.stretches[0].narrow;
            auto t0 = n0 ? i32t : d->type;
            string x = Zero(t0);
            auto wide = false;
            if (init) {
                auto v = Gen(init, m);
                CheckWrite(d, v, m, vd->line);
                x = ToVec(v, t0);
                wide = v.sh == SV && Wide64(v.t) && !v.n32;
                if (!n0 && dv.stretches[0].writes == 1 && !v.low.empty()) fromfloat[d] = { v.low, v.all32 };
            }
            auto wname = anyw ? cg.Unique2(base) : string();
            auto nname = anyn ? cg.Unique2(cat(base, "n")) : string();
            if (anyw) L(VT(d->type), " ", wname, " = ", n0 ? Zero(d->type) : x, ";");
            if (anyn) L(VT(i32t), " ", nname, " = ", n0 ? x : Zero(i32t), ";");
            vforms[d] = { wname, nname };
            vname[d] = { n0 ? nname : wname };
            vdeclm[d] = m;
            EnterStretch(d, dv.stretches[0], wide);
            return;
        }
        if (narrowon && Wide64(d->type) && wideonly.count(d))
            Wider(vd->line, cat("`", d->name, "`, which a reference names or a statement run lane by lane writes"));
        auto &ls = Leaves(d->type);
        vector<string> x;
        if (init) {
            auto v = Gen(init, m);
            x = LV(v, d->type);
        } else {
            for (auto &l : ls) x.push_back(Zero(l.t));
        }
        vector<string> names;
        for (size_t i = 0; i < ls.size(); i++) {
            auto name = cg.Unique2(cat(base, LeafSuffix(ls[i].path)));
            L(LT(ls[i].t), " ", name, " = ", x[i], ";");
            names.push_back(name);
        }
        vname[d] = names;
        vdeclm[d] = m;
    }
    // An array local: a C array of vectors per leaf of its elements, set
    // element by element from its initializer.
    void DeclArr(const VarDef *d, Node *init, const string &base, const string &m) {
        auto n = cg.ArrSize(d->type->arr);
        auto et = d->type->arr->sub;
        auto &ls = Leaves(et);
        vector<string> names;
        for (auto &l : ls) {
            auto name = cg.Unique2(cat(base, LeafSuffix(l.path)));
            L(LT(l.t), " ", name, "[", n, "];");
            names.push_back(name);
        }
        vname[d] = names;
        vdeclm[d] = m;
        auto lit = init && !Uni(init) ? Is<ArrayLit>(init) : nullptr;
        if (lit && !lit->fillval) {
            for (size_t k = 0; k < lit->elems.size(); k++) {
                auto v = Gen(lit->elems[k], m);
                auto x = LV(v, et);
                for (size_t i = 0; i < ls.size(); i++) L(names[i], "[", k, "] = ", x[i], ";");
            }
            return;
        }
        auto at = cg.T();
        vector<string> x;
        if (lit) {
            auto v = Gen(lit->fillval, m);
            x = LV(v, et);
            for (size_t i = 0; i < ls.size(); i++) x[i] = NewL(ls[i].t, x[i]);
        } else if (init) {
            auto v = GenUni(init, m);
            auto a = AggText(v);
            for (auto &l : ls)
                x.push_back(IsBoolT(l.t) ? cat("gs_vmsplat(", U, ", ", a, ".e[", at, "]", l.path, ")")
                                         : cat("gs_vsplat(", TN(l.t), ", ", U, ", ", a, ".e[", at, "]", l.path, ")"));
        } else {
            for (auto &l : ls) x.push_back(Zero(l.t));
        }
        L("for (int64_t ", at, " = 0; ", at, " < ", n, "; ", at, "++) {");
        for (size_t i = 0; i < ls.size(); i++) L("    ", names[i], "[", at, "] = ", x[i], ";");
        L("}");
    }

    // While Merge runs an arm: the locals the arm has assigned, each leaf
    // under a name of the arm's own.
    vector<const VarDef *> *phi = nullptr;

    // Leaf i of d takes x in the lanes of m: the one place a varying local
    // takes a value.
    // The stretch the emission is in from here on.
    // `wide`: the value it starts with is in 64-bit lanes already, for a
    // reason of its own.
    void EnterStretch(const VarDef *d, const Var::Stretch &st, bool wide) {
        if (&st != &vars[d].stretches[0]) fromfloat.erase(d);
        auto &f = vforms[d];
        vname[d] = { st.narrow ? f.second : f.first };
        if (st.narrow) {
            vnarrow.insert(d);
            needs |= st.needs;
            if (st.needs && !quiet)
                cg.SpmdNote(loop, cat("32-bit lanes for `", d->name, "`: ", NeedsText(st.needs)));
        } else {
            vnarrow.erase(d);
            if (!wide)
                Wider(Line { st.wideline, loop->line.fileidx },
                      cat("`", d->name, "` is written a value with no 32-bit bound"));
        }
    }
    // A write that starts a stretch: the variable's vector from here on.
    void BeginStretch(const void *key, const Val &v) {
        auto it = stretchat.find(key);
        if (it == stretchat.end() || !vforms.count(it->second.first)) return;
        EnterStretch(it->second.first, vars[it->second.first].stretches[(size_t)it->second.second],
                     v.sh == SV && Wide64(v.t) && !v.n32);
    }
    // The assumptions the loop's entry can test: its own range, and
    // variables that exist there, which are globals and the enclosing
    // function's that the scalar emitter has named by now.
    uint32_t Usable() {
        uint32_t u = 0;
        for (size_t k = 0; facts && k < facts->assumes.size() && k < 32; k++) {
            auto e = facts->assumes[k].expr;
            auto id = e ? Is<Ident>(e) : nullptr;
            auto d = id ? id->vdef : nullptr;
            auto it = d ? vars.find(d) : vars.end();
            auto body = it != vars.end() && it->second.body;
            if (!e || (d && !body && (d->isglobal || cg.vnames.count(d)))) u |= 1u << k;
        }
        return u;
    }
    // The test of the assumptions `bits`, given the C value of each one's
    // expression, and the loop's counter and bound of C type ct.
    string EntryTest(uint32_t bits, const vector<string> &vals, TypeExpr *ct, const string &lo,
                     const string &hi) {
        string t;
        auto term = [&](const string &x) { Append(t, t.empty() ? "" : " && ", x); };
        for (size_t k = 0; k < facts->assumes.size(); k++) {
            if (!(bits >> k & 1)) continue;
            auto &as = facts->assumes[k];
            auto lob = CodeGen::IntStr(as.lo), hib = CodeGen::IntStr(as.hi);
            if (!as.expr) {
                if (IsUnsigned(ct->intstorage)) {
                    term(cat("(uint64_t)(", hi, ") <= (uint64_t)", hib));
                } else {
                    term(cat("(int64_t)(", lo, ") >= ", lob));
                    term(cat("(int64_t)(", hi, ") <= ", hib));
                }
                continue;
            }
            auto vt = cg.OperandT(as.expr->exprtype);
            if (IsInt(vt) && IsUnsigned(vt->intstorage)) {
                term(cat("(uint64_t)(", vals[k], ") <= (uint64_t)", hib));
            } else {
                term(cat("(int64_t)(", vals[k], ") >= ", lob));
                term(cat("(int64_t)(", vals[k], ") <= ", hib));
            }
        }
        return t;
    }
    // What the entry test's assumptions `bits` are, for the report.
    string NeedsNames(uint32_t bits) {
        string names;
        for (size_t k = 0; facts && k < facts->assumes.size(); k++) {
            if (!(bits >> k & 1)) continue;
            auto id = facts->assumes[k].expr ? Is<Ident>(facts->assumes[k].expr) : nullptr;
            Append(names, names.empty() ? "" : " and ",
                   id && id->vdef ? cat("`", id->vdef->name, "`") : string("the loop's own range"));
        }
        return names;
    }
    string NeedsText(uint32_t bits) {
        return cat("bounded by ", NeedsNames(bits), ", unknown here: tested at entry");
    }

    void SetLeaf(const VarDef *d, size_t i, const TypeExpr *lt, const string &m, const string &x) {
        if (phi) {
            if (std::find(phi->begin(), phi->end(), d) == phi->end()) phi->push_back(d);
            auto name = NewL(lt, x);
            vname[d][i] = name;
            return;
        }
        Blend(lt, vname[d][i], vdeclm[d], m, x);
    }

    // An `if` on a varying condition whose arms only assign locals (PureArms).
    // Each arm computes what it assigns into temporaries, for every lane and
    // from the values before the `if`, and each leaf assigned then takes the
    // arm's value its lane's condition picks: one select per leaf, and the
    // arms' operations side by side, where blending statement by statement
    // would chain the second arm's behind the first's.
    void Merge(IfExpr *f, const string &m, const string &cm) {
        auto saved = vname;
        auto outer = phi;
        vector<const VarDef *> assigned;
        unordered_map<const VarDef *, vector<string>> tn, en;
        phi = &assigned;
        {
            Ahead ahead(*this, m, cg.spmdcheck ? cm : string());
            Arm(f->thenb, m, nullptr);
        }
        for (auto d : assigned) tn[d] = vname[d];
        vname = saved;
        if (f->elseb) {
            Ahead ahead(*this, m, cg.spmdcheck ? NewM(MOp1("not", cm)) : string());
            Arm(f->elseb, m, nullptr);
            for (auto d : assigned)
                if (saved.count(d)) en[d] = vname[d];
            vname = saved;
        }
        phi = outer;
        for (auto d : assigned) {
            if (!saved.count(d)) continue;   // Declared in an arm, and gone with it.
            auto &was = saved[d];
            auto &a = tn.count(d) ? tn[d] : was;
            auto &b = en.count(d) ? en[d] : was;
            auto &ls = Leaves(IsLane(d->type) ? ST(d) : d->type);
            for (size_t i = 0; i < ls.size(); i++)
                if (a[i] != was[i] || b[i] != was[i]) SetLeaf(d, i, ls[i].t, m, Sel(ls[i].t, cm, a[i], b[i]));
        }
    }

    // An assignment: the place and its checks, the old value where the
    // operator reads it, then the right side, as the scalar loop orders them.
    // The variable an assignment writes, where it is one with stretches.
    const VarDef *Stretched(const Pl &pl, Node *lval) {
        return pl.k == Pl::LOCAL && Is<Ident>(lval) && vforms.count(pl.d) ? pl.d : nullptr;
    }

    void AssignStmt(Assign *a, const string &m) {
        auto pl = Resolve(a->lval, m);
        auto sd = Stretched(pl, a->lval);
        if (a->op == T_ASSIGN) {
            auto v = Gen(a->rhs, m);
            if (sd) {
                CheckWrite(a, v, m, a->line);
                BeginStretch(a, v);
                pl.t = ST(sd);
            }
            Store(pl, m, v);
            return;
        }
        auto old = Load(pl, m);
        if (sd && !vnarrow.count(sd))
            if (auto ff = fromfloat.find(sd); ff != fromfloat.end()) {
                old.low = ff->second.first;
                old.all32 = ff->second.second;
            }
        if (pl.k == Pl::LOCAL && !Spec(a->rhs)) old = Snap(old, pl.t);
        auto r = Gen(a->rhs, m);
        if (sd) {
            // At the type of the stretch it writes where the operation
            // allows that, and as declared otherwise: the store converts.
            BeginStretch(a, old);
            pl.t = ST(sd);
            auto t = sd->type;
            if (vnarrow.count(sd) && !cg.spmdcheck) {
                if (Narrow32(a->op, a->rhs, false)) {
                    t = i32t;
                } else if (CanNarrow(old) && CanNarrow(r) && Narrow32(a->op, a->rhs, true)) {
                    t = i32t;
                    needs |= old.nbits | r.nbits;
                }
            }
            auto v = ArithVal(a->op, t, old, t, r, cg.OperandT(a->rhs->exprtype), a->rhs, DivisorKind(a), m,
                              a->line);
            CheckWrite(a, v, m, a->line);
            Store(pl, m, v);
            return;
        }
        auto v = ArithVal(a->op, pl.t, old, pl.t, r, cg.OperandT(a->rhs->exprtype), a->rhs, DivisorKind(a), m,
                          a->line);
        Store(pl, m, v);
    }

    void IncDecStmt(IncDec *i, const string &m) {
        auto pl = Resolve(i->lval, m);
        auto old = Load(pl, m);
        auto t = pl.t;
        if (auto sd = Stretched(pl, i->lval)) {
            BeginStretch(i, old);
            pl.t = ST(sd);
            t = vnarrow.count(sd) && !cg.spmdcheck ? i32t : sd->type;
        }
        auto one = cat("gs_vconst(", TN(t), ", ", U, ", 1)");
        Val v { SV, NewV(t, Op2(i->op == T_INC ? "add" : "sub", t, ToVec(old, t), one)), t };
        if (Is<Ident>(i->lval)) CheckWrite(i, v, m, i->line);
        Store(pl, m, v);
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
        if (perlane.count(s)) {
            PerLane(s, m);
            return m;
        }
        if (Uni(s)) {
            UniStmt(s, m);
            return m;
        }
        switch (s->nkind) {
            case NK_VarDecl: Decl(static_cast<VarDecl *>(s), m); break;
            case NK_Assign: AssignStmt(static_cast<Assign *>(s), m); break;
            case NK_IncDec: IncDecStmt(static_cast<IncDec *>(s), m); break;
            case NK_IfExpr: If(static_cast<IfExpr *>(s), m, nullptr); break;
            case NK_While: case NK_ForLoop: case NK_LoopExpr: Loop(s, m); break;
            case NK_Break: case NK_Continue: Jump(s, m); break;
            case NK_Return: Ret(static_cast<Return *>(s), m); break;
            case NK_Block: Stmts(static_cast<Block *>(s), m, nullptr); break;
            case NK_InlineBlock: Inline(static_cast<InlineBlock *>(s), m, nullptr); break;
            case NK_Call: {
                auto c = static_cast<Call *>(s);
                if (c->builtin == B_ASSERT) Assert(c, m);
                else Gen(s, m);
                break;
            }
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
        auto rt = out ? LaneT(f) : cg.OperandT(f->exprtype);
        if (out && (cg.IsVoidT(rt) || !f->elseb)) out = nullptr;
        auto c = Gen(f->cond, m);
        if (c.sh == SU) {
            // Every lane takes the same arm: a C branch around the lowered arms.
            Val res;
            if (out) res = Fresh(rt);
            L("if (", c.s, ") {");
            cg.ind++;
            Val tv;
            Arm(f->thenb, m, out && HasValue(f->thenb) ? &tv : nullptr);
            if (out) Put(res, m, tv);
            cg.ind--;
            if (f->elseb) {
                L("} else {");
                cg.ind++;
                Val ev;
                Arm(f->elseb, m, out && HasValue(f->elseb) ? &ev : nullptr);
                if (out) Put(res, m, ev);
                cg.ind--;
            }
            L("}");
            if (out) *out = res;
            return;
        }
        // The condition may name a bool that either arm assigns.
        auto cm = NewM(ToMask(c));
        if (out && LightValue(f->thenb) && LightValue(f->elseb)) {
            // Two values and nothing else: a select.
            Val tv, ev;
            {
                Ahead ahead(*this, m, cg.spmdcheck ? cm : string());
                Arm(f->thenb, m, &tv);
            }
            {
                Ahead ahead(*this, m, cg.spmdcheck ? NewM(MOp1("not", cm)) : string());
                Arm(f->elseb, m, &ev);
            }
            // An i32 where the value fits one, unless an arm is a 64-bit
            // vector: its low half would be taken here for nothing, where
            // whoever needs one takes the select's.
            auto wide = [&](const Val &v) { return v.sh == SV && v.t && Wide64(v.t); };
            auto st = SameT(rt, i32t) && (wide(tv) || wide(ev)) ? cg.OperandT(f->exprtype) : rt;
            *out = Select(st, cm, tv, ev);
            return;
        }
        if (!out && PureArms(f)) {
            Merge(f, m, cm);
            return;
        }
        auto mt = And(m, cm);
        auto mf = f->elseb ? AndNot(m, cm) : string();
        Val res;
        if (out) res = Fresh(rt);
        auto arm = [&](Node *a, const string &am) {
            auto light = Light(a);
            if (!light) {
                L("if (", Any(am), ") {");
                cg.ind++;
            }
            Val v;
            Arm(a, am, out && HasValue(a) ? &v : nullptr);
            if (out) Put(res, am, v);
            if (!light) {
                cg.ind--;
                L("}");
            }
        };
        arm(f->thenb, mt);
        if (f->elseb) arm(f->elseb, mf);
        if (out) *out = res;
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
        // A counted loop's bounds, once, the low one first; a sequence's
        // elements and their count.
        TypeExpr *ct = nullptr;
        string k, hi, elems;
        Val hv;
        auto kvary = false;
        auto seq = fl && (fl->iterkind == IK_ARRAY || fl->iterkind == IK_SLICE);
        if (seq) {
            auto lv = cg.GenLoc(fl->iter);
            if (lv.t->kind == TY_REF) cg.DerefLoc(lv);
            auto v = cg.ArrayView(lv);
            ct = cg.ast.inttypes[IS_I64];
            hi = cg.T();
            L("int64_t ", hi, " = ", v.len, ";");
            auto ect = cg.CT(v.elem);
            elems = cg.T();
            L(ect, " *", elems, " = ", v.typedelems ? v.elems : cat("(", ect, " *)(", v.elems, ")"), ";");
            k = fl->idxdef ? cg.LocalName(fl->idxdef) : cg.T();
            L("int64_t ", k, " = 0;");
            hv = { SU, hi, ct };
        } else if (fl) {
            auto r = Is<RangeExpr>(fl->iter);
            ct = r ? r->exprtype : fl->iter->exprtype;
            auto cct = cg.CT(ct, false);
            kvary = vars[fl->vdef].shape == SV;
            if (kvary) {
                k = NewV(ct, ToVec(Gen(r->lo, m), ct));
                vname[fl->vdef] = { k };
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
        // A nested marked loop can share the partition check where the
        // lanes enter it together and read the same arrays.
        std::optional<CodeGen::ChunkScope> checks;
        if (fl && fl->par && m.empty() && !kvary && hv.sh == SU)
            checks.emplace(cg, fl, k, hi, [&](Node *call) { return UniTree(call); });
        // A sequence's binder, as the scalar loop binds it: a copy of the
        // iteration's element, or a pointer to it.
        auto bind = [&]() {
            if (!seq) return;
            auto iv = cg.LocalName(fl->vdef);
            auto elem = cat(elems, "[", k, "]");
            auto et = fl->vdef->type;
            if (!fl->vdef->copybind) {
                L(cg.CT(et), " ", iv, " = &", elem, ";");
            } else {
                cg.FixedLocal(et, iv, elem, true);
                cg.vnames[fl->vdef] = iv;
            }
        };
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
            bind();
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
        // With no lane on the loop is over, whatever its own test says: a
        // uniform test that can abort is not evaluated then (GenUni), so a
        // `break` under one would never be taken.
        if (!lm.empty()) L("if (!", Any(lm), ") break;");
        bind();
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
            if (c.hasres) Put(c.res, m, v);
        }
        auto &c = ctl[find()];
        L(c.brk, " = ", m.empty() ? MTrue() : MOp2("or", c.brk, m), ";");
    }

    // An inlined body: its returns take their lanes out of the rest of it.
    void Inline(InlineBlock *ib, const string &m, Val *out) {
        auto rt = out ? LaneT(ib) : cg.OperandT(ib->exprtype);
        if (out && cg.IsVoidT(rt)) out = nullptr;
        Ctl c;
        c.node = ib;
        c.sf = ib->sf;
        c.masked = true;
        auto hasret = retto.count(ib) != 0;
        if (hasret) {
            c.brk = NewM(MFalse());
            if (out) {
                c.res = Fresh(rt);
                c.hasres = true;
            }
        }
        ctl.push_back(c);
        Val tail;
        auto me = Stmts(ib->body, m, out ? &tail : nullptr);
        ctl.pop_back();
        if (!out) return;
        if (hasret) {
            Put(c.res, me, tail);
            *out = c.res;
            return;
        }
        // The body's value, at the type the call has.
        if (!IsNum(rt)) {
            *out = tail;
            out->t = tail.sh == SU || !IsLane(rt) ? rt : tail.t;
        } else if (tail.sh == SU) {
            *out = { SU, cat("((", cg.CT(rt, false), ")(", tail.s, "))"), rt };
        } else if (SameT(tail.t, rt)) {
            *out = tail;
        } else {
            *out = { SV, NewV(rt, ToVec(tail, rt)), rt };
        }
    }

    void Assert(Call *c, const string &m) {
        auto an = c->ArgNodes();
        auto ok = ToMask(Gen(an[0], m));
        if (c->nobc && !cg.spmdcheck) return;
        auto bad = AndNot(m, ok);
        if (c->req) L("if (", Any(bad), ") gs_abort(GS_E_REQUIRES, ", cg.DebugLocArgs(c->line), ");");
        else L("if (", Any(bad), ") gs_abort(GS_E_ASSERT, ", cg.LocArgs(c->line, AB_ASSERT), ");");
    }

    // A statement the lowering does not cover, a lane at a time: each lane
    // that is on runs it through the scalar emitter, on C copies of the
    // lanes' variables it names, and those it can write are stored back.
    void PerLane(Node *s, const string &m) {
        auto &ls = perlane[s];
        auto vd = Is<VarDecl>(s);
        // The lanes' variables the statement names, a reference after what
        // it is a name of.
        vector<const VarDef *> used;
        set<const VarDef *> seen;
        function<void(Node *)> walk;
        auto use = [&](const VarDef *d) {
            if (!d || !ls.env.count(d) || !seen.insert(d).second) return;
            auto al = aliasof.find(d);
            if (al != aliasof.end()) {
                walk(al->second);
                used.push_back(d);
            } else if (d == elemref || VShape(d) != SU) {
                used.push_back(d);
            }
        };
        walk = [&](Node *n) {
            if (!n) return;
            if (auto id = Is<Ident>(n)) use(id->vdef);
            RunChildren(n, walk);
        };
        walk(s);
        vector<const VarDef *> out;
        LaneWrites(s, ls.env, out);
        // What it declares is the lanes' from here on, set a lane at a time.
        if (vd)
            for (auto d : vd->defs) {
                auto &lf = Leaves(d->type);
                auto base = cat(cg.Sanitize(d->name), "_v");
                vector<string> names;
                for (auto &l : lf) {
                    auto name = cg.Unique2(cat(base, LeafSuffix(l.path)));
                    L(LT(l.t), " ", name, " = ", Zero(l.t), ";");
                    names.push_back(name);
                }
                vname[d] = names;
                vdeclm[d] = m;
            }
        auto l = cg.T();
        L("for (int ", l, " = 0; ", l, " < GS_VW(", U, "); ", l, "++) {");
        cg.ind++;
        if (!m.empty()) L("if (!gs_vmget(", U, ", ", m, ", ", l, ")) continue;");
        {
            CodeGen::NameScope ns(cg);
            for (auto d : used) LaneIn(d, l, s->line);
            cg.GenStmt(s);
            cg.termjump = false;
            for (auto d : out)
                if (std::find(used.begin(), used.end(), d) != used.end()) LaneOut(d, cg.VName(d), l);
            if (vd)
                for (auto d : vd->defs) LaneOut(d, cg.VName(d), l);
        }
        cg.ind--;
        L("}");
    }
    // Lane l's value of a variable of the lanes in a C variable of the
    // scalar emitter's kind, which the emitter then takes the variable for.
    void LaneIn(const VarDef *d, const string &l, Line line) {
        auto name = cg.Unique2(cat(cg.Sanitize(d->name), "_l"));
        auto t = d->type;
        if (d == elemref) {
            L(cg.CT(t), " ", name, " = ", seqp, " + (", ctr, " + ", l, ");");
        } else if (auto al = aliasof.find(d); al != aliasof.end()) {
            auto target = al->second;
            auto id = Is<Ident>(target);
            auto x = id && id->vdef && id->vdef->type->kind == TY_REF ? cg.VName(id->vdef)
                                                                      : cg.GenRefVal(target, line);
            L(cg.CT(t), " ", name, " = ", x, ";");
        } else if (vars[d].shape == SL) {
            auto ct = cg.CT(t, false);
            L(ct, " ", name, " = (", ct, ")((uint64_t)", VN(d), " + (uint64_t)", l, " * (uint64_t)",
              CodeGen::IntStr(vars[d].stride), ");");
        } else if (IsArr(t)) {
            auto &lf = Leaves(t->arr->sub);
            auto k = cg.T();
            L(cg.CT(t), " ", name, ";");
            L("for (int64_t ", k, " = 0; ", k, " < ", cg.ArrSize(t->arr), "; ", k, "++) {");
            for (size_t i = 0; i < lf.size(); i++)
                L("    ", name, ".e[", k, "]", lf[i].path, " = ", Get(lf[i].t, cat(vname[d][i], "[", k, "]"), l), ";");
            L("}");
        } else if (IsLane(t)) {
            L(IsBoolT(t) ? string("uint8_t") : cg.CT(t, false), " ", name, " = ", Get(ST(d), VN(d), l), ";");
        } else {
            auto &lf = Leaves(t);
            L(cg.CT(t), " ", name, ";");
            for (size_t i = 0; i < lf.size(); i++) L(name, lf[i].path, " = ", Get(lf[i].t, vname[d][i], l), ";");
        }
        cg.vnames[d] = name;
    }
    // The C variable `name` back into lane l of the variable's vectors.
    void LaneOut(const VarDef *d, const string &name, const string &l) {
        auto t = d->type;
        if (IsArr(t)) {
            auto &lf = Leaves(t->arr->sub);
            auto k = cg.T();
            L("for (int64_t ", k, " = 0; ", k, " < ", cg.ArrSize(t->arr), "; ", k, "++) {");
            cg.ind++;
            for (size_t i = 0; i < lf.size(); i++)
                Set(lf[i].t, cat(vname[d][i], "[", k, "]"), l, cat(name, ".e[", k, "]", lf[i].path));
            cg.ind--;
            L("}");
            return;
        }
        auto &lf = Leaves(t);
        for (size_t i = 0; i < lf.size(); i++) Set(lf[i].t, vname[d][i], l, cat(name, lf[i].path));
    }

    // a and b, two vectors of a reduction's accumulators, as one.
    string FoldV(ReduceOp op, const TypeExpr *t, const string &a, const string &b) {
        switch (op) {
            case RO_MUL: return Op2("mul", t, a, b);
            case RO_AND: return Op2("and", t, a, b);
            case RO_OR:  return Op2("or", t, a, b);
            case RO_XOR: return Op2("xor", t, a, b);
            case RO_MIN: return Sel(t, Op2("lt", t, b, a), b, a);
            case RO_MAX: return Sel(t, Op2("lt", t, a, b), b, a);
            default:     return Op2("add", t, a, b);
        }
    }

    // One vector of iterations from `at` on, every lane on. What the body
    // declares has a C name per copy of it.
    void Iterations(const string &at) {
        CodeGen::NameScope scope(cg);
        ctr = at;
        vforms.clear();
        vnarrow.clear();
        fromfloat.clear();
        // The vector's own elements, where they lie.
        Pl own;
        own.k = Pl::MEM;
        own.t = own.elem = seqelem;
        own.p = seqp;
        own.n = seqn;
        own.b = ctr;
        own.own = true;
        if (seqelem) {
            if (loop->idxdef) vname[loop->idxdef] = { ctr };
            if (!elemref) {
                // A binder that is a copy, or the element as a variable of
                // the lanes: the vector's elements, read once.
                const VarDef *d = ownvd ? ownvd : loop->vdef;
                auto v = Load(own, "");
                vname[d] = LV(v, seqelem);
                vdeclm[d] = "";
            }
        } else {
            vname[loop->vdef] = { ctr };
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
        if (ownvd) {
            // What the body can have written of the elements, stored once.
            auto &ls = Leaves(seqelem);
            for (size_t i = 0; i < ls.size(); i++) {
                if (!ownwritten[i]) continue;
                auto pl = own;
                pl.t = ls[i].t;
                pl.path = ls[i].path;
                Store(pl, "", { SV, vname[ownvd][i], ls[i].t });
            }
        }
    }

    // The most parts of a float reduction's row that get a copy of the body
    // each. Only a row of f64s in 128 bits has more, and gets none.
    static constexpr int MAXPARTS = 4;

    // The vector loop: whole vectors of iterations from the counter on,
    // leaving the counter where the scalar loop takes over. A range's
    // counter is its binder; a sequence's counts its elements.
    //
    // A reduction's variable is an accumulator per lane. An integer's starts
    // at the operation's identity and is folded into the variable behind the
    // loop. A float's (§11.3) is a part of the block's row of GS_RED_LANES
    // lanes, gs_lane<k> of the function the loop is outlined in
    // (CodeGen::EmitParBody), the vectors taking the parts in turn; of a
    // short range, whose iterations have a lane each, it starts at the
    // identity in every vector and the lanes are handed over behind it. An
    // integer's beside a float's is kept in gs_ints<k> from block to block.
    void Emit(TypeExpr *ct, const string &counter, const string &lov, const string &hiv, bool fromzero) {
        ctr = counter;
        // A reduction's variable is the lanes' for now, whatever the scalar
        // loop reaches it through.
        auto fvptr = cg.fvptr;
        auto &reds = loop->reductions;
        for (auto &[d, op] : reds) cg.fvptr.erase(d);
        U = cat(unit);
        i32t = cg.ast.inttypes[IS_I32];
        narrowon = facts && cg.spmdranges && unit < 64;
        needs = 0;
        vname.clear();
        vdeclm.clear();
        unimemo.clear();
        specmask.clear();
        ctl.clear();
        auto w = cat("GS_VW(", U, ")");
        auto more = [&](const string &n) {
            if (IntBits(ct->intstorage) < 64) return cat("(int64_t)", hiv, " - (int64_t)", counter, " >= ", n);
            if (fromzero && !IsUnsigned(ct->intstorage)) return cat(hiv, " - ", counter, " >= ", n);
            return cat(counter, " < ", hiv, " && (uint64_t)", hiv, " - (uint64_t)", counter, " >= (uint64_t)", n);
        };
        if (reds.empty()) {
            L("for (; ", more(w), "; ", counter, " += ", w, ") {");
            cg.ind++;
            Iterations(counter);
            cg.ind--;
            L("}");
            return;
        }
        auto blocked = loop->HasFloatReduction();
        auto flt = [&](size_t i) { return reds[i].first->type->kind == TY_FLT; };
        auto rows = cat("(GS_RED_LANES / ", w, ")");
        auto identity = [&](size_t i) {
            auto [d, op] = reds[i];
            return ToVec({ SU, cg.ReduceIdentity(op, d->type), d->type }, d->type);
        };
        auto lanes = [&](const char *op, size_t i, const string &part, const string &v = {}) {
            return cat(op, "(", TN(reds[i].first->type), ", ", U, ", ", flt(i) ? "gs_lane" : "gs_ints", i,
                       part.empty() ? "" : cat(" + ", part, " * ", w), v.empty() ? "" : ", ", v, ")");
        };
        L("if (", more(w), ") {");
        cg.ind++;
        vector<string> acc, parts;
        for (size_t i = 0; i < reds.size(); i++) {
            auto t = reds[i].first->type;
            acc.push_back(cg.Unique2(cat(cg.Sanitize(reds[i].first->name), "_v")));
            parts.push_back(flt(i) ? cg.Unique2(cat(acc[i], "s")) : string());
            if (!flt(i)) {
                L(VT(t), " ", acc[i], " = ", blocked ? lanes("gs_vload", i, "") : identity(i), ";");
                continue;
            }
            auto j = cg.T();
            L(VT(t), " ", parts[i], "[", rows, "];");
            L("for (int ", j, " = 0; ", j, " < ", rows, "; ", j, "++) ", parts[i], "[", j, "] = ", identity(i), ";");
        }
        // A short body several times over, each copy with accumulators of its
        // own: one accumulation waits for the last, and more run at once than
        // one variable's. A float's copies are the parts of a row.
        if (auto copies = Copies(); copies > 1) {
            if (blocked) copies = MAXPARTS;
            auto step = blocked ? string("GS_RED_LANES") : cat(copies, " * ", w);
            auto when = [&](int c) { return cat("#if GS_RED_LANES / ", w, " > ", c); };
            vector<vector<string>> names;
            for (auto c = 0; c < copies; c++) {
                names.push_back(acc);
                if (c && blocked) L(when(c));
                for (size_t i = 0; i < reds.size(); i++) {
                    if (!flt(i) && !c) continue;
                    names[(size_t)c][i] = cg.Unique2(cat(acc[i], c));
                    L(VT(reds[i].first->type), " ", names[(size_t)c][i], " = ", identity(i), ";");
                }
                if (c && blocked) L("#endif");
            }
            L(blocked ? cat("if (!gs_short && ", rows, " <= ", copies, ") ") : string(),
              "for (; ", more(step), "; ", counter, " += ", step, ") {");
            cg.ind++;
            for (auto c = 0; c < copies; c++) {
                if (c && blocked) L(when(c));
                for (size_t i = 0; i < reds.size(); i++) vname[reds[i].first] = { names[(size_t)c][i] };
                auto at = counter;
                if (c) {
                    at = cg.T();
                    auto cct = cg.CT(ct, false);
                    L(cct, " ", at, " = (", cct, ")(", counter, " + ", c, " * ", w, ");");
                }
                Iterations(at);
                if (c && blocked) L("#endif");
            }
            cg.ind--;
            L("}");
            for (auto c = 0; c < copies; c++) {
                if (c && blocked) L(when(c));
                for (size_t i = 0; i < reds.size(); i++) {
                    auto &n = names[(size_t)c][i];
                    if (flt(i)) L(parts[i], "[", c, "] = ", n, ";");
                    else if (c) L(acc[i], " = ", FoldV(reds[i].second, reds[i].first->type, acc[i], n), ";");
                }
                if (c && blocked) L("#endif");
            }
        }
        L("for (; ", more(w), "; ", counter, " += ", w, ") {");
        cg.ind++;
        auto part = cg.T();
        if (blocked)
            L("int ", part, " = (int)(((uint64_t)", counter, " - (uint64_t)", lov, ") / ", w, " % ", rows, ");");
        for (size_t i = 0; i < reds.size(); i++) {
            vname[reds[i].first] = { acc[i] };
            if (!flt(i)) continue;
            L(VT(reds[i].first->type), " ", acc[i], " = ", parts[i], "[", part, "];");
            L("if (gs_short) ", acc[i], " = ", identity(i), ";");
        }
        Iterations(counter);
        if (blocked) {
            L("if (gs_short) {");
            cg.ind++;
            for (size_t i = 0; i < reds.size(); i++)
                if (flt(i)) L(lanes("gs_vstore", i, "", acc[i]), ";");
            cg.spmdtake(w);
            cg.ind--;
            L("} else {");
            for (size_t i = 0; i < reds.size(); i++)
                if (flt(i)) L("    ", parts[i], "[", part, "] = ", acc[i], ";");
            L("}");
        }
        cg.ind--;
        L("}");
        for (size_t i = 0; i < reds.size(); i++) {
            auto [d, op] = reds[i];
            auto l = cg.T();
            if (flt(i)) {
                L("for (int ", l, " = 0; ", l, " < ", rows, "; ", l, "++) ",
                  lanes("gs_vstore", i, l, cat(parts[i], "[", l, "]")), ";");
            } else if (blocked) {
                L(lanes("gs_vstore", i, "", acc[i]), ";");
            } else {
                auto loc = cg.VarLoc(d).s;
                auto dct = cg.CT(d->type);
                L("for (int ", l, " = 0; ", l, " < ", w, "; ", l, "++) ", loc, " = (", dct, ")(",
                  cg.ReduceFold(op, d->type, loc, Get(d->type, acc[i], l), loop->line), ");");
            }
        }
        cg.ind--;
        L("}");
        cg.fvptr = fvptr;
    }

    // ------------------------------------------------------------------
    // A loop with a reduction, once classified: whether its lanes pay.

    // Code without a loop or a jump in it, or a call the lanes make one by
    // one: what a C compiler can vectorize too.
    bool Straight(Node *n) {
        if (!n) return true;
        if (IsLoop(n) || perlane.count(n) || n->nkind == NK_Break || n->nkind == NK_Continue ||
            n->nkind == NK_Return)
            return false;
        if (auto c = Is<Call>(n); c && LaneFnOf(c) == LF_CALL) return false;
        auto ok = true;
        RunChildren(n, [&](Node *ch) { ok = ok && Straight(ch); });
        return ok;
    }
    // How many times over Emit writes a short body, each with accumulators
    // of its own: until those fill four registers, at the widest type in it.
    static constexpr int SHORTCOST = 16;
    int Copies() {
        if (!Straight(loop->body) || Cost(loop->body) > SHORTCOST) return 1;
        return std::max(1, 4 * unit / std::max(maxbits, unit));
    }
    // A table lookup with next to nothing done to what it reads: a gather is
    // slower than a load per lane, and the lanes have no work to win it back.
    bool MostlyLookups() {
        auto lookups = 0, ops = 0;
        auto plain = true;
        function<void(Node *)> walk = [&](Node *n) {
            if (!n) return;
            if (auto ix = Is<Index>(n)) {
                if (!UniTree(ix->idx) && !(ShapeOf(ix->idx) == SL && Stride(ix->idx) == 1)) lookups++;
            } else if (n->nkind == NK_IfExpr) {
                plain = false;
            } else if (n->nkind == NK_Binary || n->nkind == NK_Unary || n->nkind == NK_Assign ||
                       n->nkind == NK_IncDec || n->nkind == NK_Call) {
                ops++;
            }
            RunChildren(n, walk);
        };
        walk(loop->body);
        return lookups && plain && ops <= 2 * lookups;
    }
    // Whether no statement of the body runs in lanes but one by one.
    bool AllPerLane() {
        auto b = loop->body;
        if (b->tail && !perlane.count(b->tail)) return false;
        return (b->tail || !b->stmts.empty()) &&
               std::all_of(b->stmts.begin(), b->stmts.end(), [&](Node *n) { return perlane.count(n) != 0; });
    }
    // The preprocessor's condition for the lanes, by what was measured
    // (bench/spmd/REDUCTIONS.md); "" where they never pay, `note` saying why.
    // Without them the loop is the C compiler's to vectorize.
    string When(string &note) {
        if (loop->reductions.empty() || cg.spmdsums) return "GS_SPMD";
        if (AllPerLane()) {
            note = "a reduction whose every statement would run lane by lane";
            return "";
        }
        // A float's fixed order (§11.3) is one no C compiler vectorizes well.
        // Two lanes, which are an f64's in 128 bits, are too few, and so are
        // four with a lookup in each.
        if (loop->HasFloatReduction()) {
            if (unit < 64 && !MostlyLookups()) return "GS_SPMD";
            note = "lanes from AVX2 up";
            return "GS_SPMD && GS_VBITS >= 256";
        }
        if (!Straight(loop->body)) {
            note = "lanes from AVX2 up";
            return "GS_SPMD && GS_VBITS >= 256";
        }
        if (MostlyLookups()) {
            note = "a reduction of table lookups with little else to do, faster one by one";
            return "";
        }
        note = "lanes from AVX2 up, but not under clang, whose own vectors are as fast here";
        return "GS_SPMD && GS_VBITS >= 256 && !GS_SPMD_CLANG";
    }
};

// One line per marked loop under GOOSE_SPMD_REPORT: lowered, or what kept it
// from being, and a line per statement of a lowered loop that runs lane by
// lane. A loop the optimizer copied into several callers reports once.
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
// `scalar` emits from the head it is given and the preprocessor condition the
// lanes run under (Spmd::When). With the lane layer that loop
// runs the iterations left over, from where the counter stands; without it
// (MSVC, TinyCC, a debug build) it is the loop as it has always been
// written, counter and pragma included, which is the form MSVC's vectorizer
// takes. The result is that condition, or "" and nothing emitted where the
// loop is not lowered. It is the loop's own: a marked loop in the body has
// another.
inline string CodeGen::SpmdLoop(ForLoop *f, TypeExpr *ct, const string &ctr, const string &lov,
                              const string &hiv, bool fromzero,
                              const function<void(const string &, const string &)> &scalar, const ArrView *seq) {
    if (!spmdon) return {};
    if (linedirs) {
        SpmdNote(f, "not lowered: built for a debugger");
        return {};
    }
    Spmd s(*this, f);
    if (seq) {
        // A binder that is a copy is a value of the lanes; one that is a
        // reference needs only the fields the body names to be.
        if (!IsFix(seq->elem) || (!f->byref && !s.Low(seq->elem))) {
            SpmdNote(f, cat("not lowered: elements that are neither numbers, bools nor structs of "
                            "them (line ", f->line.line, ")"));
            return {};
        }
        s.seqelem = seq->elem;
        if (f->byref) s.elemref = f->vdef;
        s.Promote();
    }
    if (auto lf = ast.lanefacts.find(f); lf != ast.lanefacts.end()) s.facts = &lf->second;
    s.FindAccumulated();
    if (!s.Classify()) {
        SpmdNote(f, cat("not lowered: ", s.why, " (line ", s.whyline.line, ")"));
        return {};
    }
    vector<const Node *> lanestmts = s.perlaneorder;
    // What the loop may assume of values it tests on entry, where any 64-bit
    // integer fits 32 bits for it: the body classified again with those.
    s.usable = spmdranges && s.facts && !s.facts->assumed.empty() ? s.Usable() : 0;
    if (s.usable) {
        s.assume = true;
        if (!s.Classify()) {
            s.assume = false;
            s.usable = 0;
            s.Classify();
        }
    }
    string note;
    auto when = s.When(note);
    if (when.empty()) {
        SpmdNote(f, cat("not lowered: ", note, " (line ", f->line.line, ")"));
        return {};
    }
    SpmdNote(f, cat("lowered, unit ", s.unit));
    if (!note.empty()) SpmdNote(f, cat("a reduction: ", note));
    for (auto n : lanestmts)
        SpmdNote(f, cat("lane by lane (line ", n->line.line, "): ", s.perlane[n].why, " (line ",
                        s.perlane[n].line.line, ")"));
    L("{");
    ind++;
    L("#if ", when);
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
        auto outer = spmdbody;
        spmdbody = true;
        if (s.assume) {
            // The loop for the values the entry test admits, and behind it
            // the loop for any values, which runs what the first left: all
            // of it where the test fails. The test is known once the first
            // is emitted, and is what its narrowing relied on.
            vector<string> vals;
            for (size_t k = 0; k < s.facts->assumes.size(); k++) {
                auto e = s.facts->assumes[k].expr;
                vals.push_back(e && (s.usable >> k & 1) ? GenVal(e) : string());
            }
            auto at = body.size();
            {
                // The body's C names are this emission's own.
                NameScope first(*this);
                ind++;
                s.Emit(ct, ctr, lov, hi, fromzero);
                ind--;
            }
            if (auto tested = s.needs) {
                body.insert(at, cat(string((size_t)ind * 4, ' '), "if (",
                                    spmdentry ? s.EntryTest(tested, vals, ct, ctr, hi) : string("0"), ") {\n"));
                L("}");
                SpmdNote(f, cat("entry test: ", s.NeedsNames(tested), " within 2^30; past that, the same "
                                "loop with those values in 64-bit lanes"));
                s.assume = false;
                s.quiet = true;
                [[maybe_unused]] auto unit = s.unit;
                s.Classify();
                // Only one of the two can find a whole vector left, so only
                // one hands over a float reduction's lanes.
                assert(!f->HasFloatReduction() || s.unit == unit);
                NameScope second(*this);
                s.Emit(ct, ctr, lov, hi, fromzero);
            }
        } else {
            s.Emit(ct, ctr, lov, hi, fromzero);
        }
        spmdbody = outer;
    }
    L("#endif");
    // The iterations left over are fewer than a vector's: nothing for the C
    // compiler to vectorize.
    auto pad = string((size_t)ind * 4, ' ');
    auto ict = seq ? string("int64_t") : CT(ct);
    scalar(cat("#if ", when, "\n", pad, "GS_SPMD_REST\n", pad, "for (; ", ctr, " < ", hi, "; ", ctr,
               "++) {\n", pad, "#else\n", pad, "GS_SIMD_LOOP\n", pad, "for (", ict, " ", ctr, " = ", lov,
               "; ", ctr, " < ", seq ? cat("(", hiv, ")") : hiv, "; ", ctr, "++) {\n", pad, "#endif"), when);
    ind--;
    L("}");
    return when;
}

}  // namespace goose
