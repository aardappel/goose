// Goose compiler — loops whose iterations are independent in memory. Judged by
// the bounds-check pass as it walks a loop nobody marked (BCE::JudgeLoop), for
// codegen to state to the C compiler (ForLoop::indep), which otherwise has to
// prove it of pointers it knows nothing about, and leaves the loop scalar where
// it cannot.
//
// The rule is `simd for`'s (§11.3) asked as a question. It reads the body as a
// list of element accesses, each a path from a variable through fields,
// elements and stored references, and holds where no store can name what
// another iteration reads or writes:
//
//  * two paths from one variable are told apart by their fields and by their
//    indices, each a multiple of the loop's counter plus what the loop leaves
//    alone (Lin);
//  * two variables are told apart by the storage they own or were handed
//    (BCE::UltOf, BCE::ClassesApart), or by the scalars accessed being of
//    different types.
//
// Everything the body may hold is listed: a node of any other kind refuses, as
// do a call the inliner left, a write to a variable that outlives an iteration,
// and a local that is no scalar, which the C compiler may keep in memory all
// iterations share.

#pragma once

namespace goose {

struct LoopDeps {
    BCE &b;
    ForLoop *f;
    string why;             // What refused the loop first.
    bool stores = false;    // The body stores to an element or a field.

    LoopDeps(BCE &_b, ForLoop *_f) : b(_b), f(_f) {}

    bool No(string s) {
        if (why.empty()) why = std::move(s);
        return false;
    }

    static bool IsScalar(TypeExpr *t) {
        return t && ((t->kind == TY_INT && t->intstorage != IS_VARINT) || t->kind == TY_FLT ||
                     t->kind == TY_BOOL);
    }

    // An expression as a refusal quotes it.
    string Quote(Node *n) {
        auto s = b.ExprText(n);
        auto end = s.find('\n');
        auto cut = end != string::npos || s.size() > 60;
        if (cut) s = cat(s.substr(0, std::min(end, size_t(60))), "...");
        return s;
    }

    // ------------------------------------------------------------------
    // Indices: k * counter + the sum of the invariant terms + c, computed at
    // i64, where a difference in c is a difference of that many elements.

    struct Lin {
        bool ok = false;
        int64_t k = 0, c = 0;
        map<string, int64_t> inv;    // Terms by what computes them (Key).
        bool Same(const Lin &o) const { return ok && o.ok && k == o.k && inv == o.inv; }
    };

    static constexpr int64_t LINMAX = int64_t(1) << 40;

    static Lin Const(int64_t c) {
        Lin l;
        l.ok = c > -LINMAX && c < LINMAX;
        l.c = c;
        return l;
    }

    // l + r * m.
    static Lin AddMul(Lin l, const Lin &r, int64_t m) {
        auto fits = [](int64_t v) { return v > -LINMAX && v < LINMAX; };
        auto small = [](int64_t v) { return v > -(1 << 21) && v < (1 << 21); };
        auto step = [&](int64_t &to, int64_t v) {
            if (!(small(m) && small(v)) && !(m == 1 || m == -1) && !(v == 1 || v == -1) && v)
                l.ok = false;
            else to += v * m;
            if (!fits(to)) l.ok = false;
        };
        l.ok = l.ok && r.ok;
        if (!l.ok) return {};
        step(l.k, r.k);
        step(l.c, r.c);
        for (auto &[key, v] : r.inv) {
            auto &to = l.inv[key];
            step(to, v);
            if (!to) l.inv.erase(key);
        }
        return l.ok ? l : Lin {};
    }

    set<VarDef *> declared;                   // By the body.
    set<VarDef *> assigned;                   // In the body, by name.
    unordered_map<VarDef *, Node *> lets;     // Scalars it declares and never assigns.
    unordered_map<VarDef *, Node *> aliases;  // References it declares and never assigns.
    VarDef *counter = nullptr;                // Of a range or count, or the index of an element.
    VarDef *elemref = nullptr;                // The binder of `for &x in a`.

    // A name for the value of n, the same for two expressions that compute the
    // same from what the loop leaves alone; false where n may vary. The body
    // stores scalars only, through accesses that are all judged against the
    // loads in n, so no length, reference or slice on a path changes.
    bool Key(Node *n, string &s) {
        if (auto i = Is<IntLit>(n)) { Append(s, "#", i->val); return true; }
        if (auto id = Is<Ident>(n)) {
            auto v = id->vdef;
            if (id->genericint) { Append(s, "#", *id->genericint); return true; }
            if (!v || v == f->vdef || v == f->idxdef || assigned.count(v)) return false;
            if (auto it = lets.find(v); it != lets.end()) return it->second && Key(it->second, s);
            if (auto it = aliases.find(v); it != aliases.end()) return Key(it->second, s);
            if (declared.count(v)) return false;
            Append(s, "v", (uintptr_t)v);
            return true;
        }
        if (auto d = Is<Dot>(n)) {
            if (d->variantconst || !Key(d->obj, s)) return false;
            if (d->IsField()) Append(s, ".", d->fieldidx);
            else Append(s, ".b", d->member);
            return true;
        }
        if (auto ix = Is<Index>(n)) {
            if (!Key(ix->obj, s)) return false;
            s += "[";
            if (!Key(ix->idx, s)) return false;
            s += "]";
            return true;
        }
        if (auto u = Is<Unary>(n)) {
            if (u->op != T_BITAND) Append(s, "u", (int)u->op, TypeKey(n->exprtype));
            return Key(u->child, s);
        }
        if (auto ac = Is<AsCast>(n)) {
            Append(s, "as", TypeKey(ac->totype));
            return Key(ac->child, s);
        }
        if (auto bn = Is<Binary>(n)) {
            Append(s, "(", (int)bn->op, TypeKey(n->exprtype), " ");
            if (!Key(bn->left, s)) return false;
            s += " ";
            if (!Key(bn->right, s)) return false;
            s += ")";
            return true;
        }
        return false;
    }

    static string TypeKey(TypeExpr *t) {
        if (!t) return "?";
        return cat(":", (int)t->kind, ".",
                   t->kind == TY_INT ? (int)t->intstorage : t->kind == TY_FLT ? (int)t->fltstorage : 0);
    }

    static bool IsI64(TypeExpr *t) { return t && t->kind == TY_INT && t->intstorage == IS_I64; }

    Lin LinOf(Node *n) {
        if (auto i = Is<IntLit>(n)) return i->uns ? Lin {} : Const(i->val);
        if (auto id = Is<Ident>(n)) {
            auto v = id->vdef;
            if (id->genericint) return Const(*id->genericint);
            if (!v) return {};
            if (v == counter && !assigned.count(v)) {
                Lin l;
                l.ok = true;
                l.k = 1;
                return l;
            }
            if (v == f->idxdef && !assigned.count(v)) {
                // The iteration's index beside a range's counter: that less
                // where the range starts.
                Lin l;
                l.ok = true;
                l.k = 1;
                l.inv["@"] = 1;
                return l;
            }
            if (v->constlit && !v->constuns && !v->constnot && !v->constflt) return Const(v->constval);
            if (auto it = lets.find(v); it != lets.end() && it->second && !assigned.count(v)) {
                // A conversion the declaration makes on the way in widens, or
                // the value is the type's own to give.
                auto it2 = it->second->exprtype;
                if (it2 && v->type && it2->kind == TY_INT && v->type->kind == TY_INT &&
                    it2->intstorage == v->type->intstorage)
                    return LinOf(it->second);
                return Invariant(n);
            }
        }
        if (auto bn = Is<Binary>(n); bn && IsI64(n->exprtype) && IsI64(bn->left->exprtype) &&
                                     IsI64(bn->right->exprtype)) {
            if (bn->op == T_PLUS || bn->op == T_MINUS) {
                auto l = LinOf(bn->left), r = LinOf(bn->right);
                if (l.ok && r.ok) {
                    auto s = AddMul(l, r, bn->op == T_PLUS ? 1 : -1);
                    if (s.ok) return s;
                }
            } else if (bn->op == T_MUL) {
                auto l = LinOf(bn->left), r = LinOf(bn->right);
                if (l.ok && !l.k && l.inv.empty()) std::swap(l, r);
                if (l.ok && r.ok && !r.k && r.inv.empty()) {
                    auto s = AddMul(Const(0), l, r.c);
                    if (s.ok) return s;
                }
            } else if (bn->op == T_SHL) {
                auto l = LinOf(bn->left), r = LinOf(bn->right);
                if (l.ok && r.ok && !r.k && r.inv.empty() && r.c >= 0 && r.c < 20) {
                    auto s = AddMul(Const(0), l, int64_t(1) << r.c);
                    if (s.ok) return s;
                }
            }
        }
        // A widening conversion keeps the value.
        if (auto ac = Is<AsCast>(n); ac && IsI64(ac->totype) && ac->child->exprtype &&
                                     ac->child->exprtype->kind == TY_INT &&
                                     ac->child->exprtype->intstorage != IS_U64 &&
                                     ac->child->exprtype->intstorage != IS_VARINT)
            return LinOf(ac->child);
        return Invariant(n);
    }

    Lin Invariant(Node *n) {
        string key;
        if (!Key(n, key)) return {};
        Lin l;
        l.ok = true;
        l.inv[key] = 1;
        return l;
    }

    // ------------------------------------------------------------------
    // Accesses.

    enum StepKind { ST_FIELD, ST_INDEX, ST_DEREF };
    struct Step {
        StepKind kind;
        int field = -1;
        Lin at;
    };
    struct Access {
        Node *n = nullptr;           // As a refusal names it.
        VarDef *root = nullptr;      // Null for storage no path here names.
        vector<Step> steps;
        TypeExpr *leaf = nullptr;    // Of the scalar read or written; null where unknown.
        Lin off;                     // Where a slice of the array indexed next starts.
        bool store = false;
        bool Derefs(size_t from = 0) const {
            for (auto i = from; i < steps.size(); i++) if (steps[i].kind == ST_DEREF) return true;
            return false;
        }
    };
    vector<Access> accesses;

    static TypeExpr *Pointee(TypeExpr *t) { return t && t->kind == TY_REF ? t->ref->sub : t; }

    void PushIndex(Access &a, const Lin &at) {
        a.steps.push_back({ ST_INDEX, -1, a.off.ok ? AddMul(at, a.off, 1) : Lin {} });
        a.off = Const(0);
    }

    // The storage n names, with the reference or slice in it followed: what a
    // field or an element of n lies in.
    bool Through(Node *n, Access &a) {
        if (auto u = Is<Unary>(n)) return u->op == T_BITAND && Through(u->child, a);
        if (auto id = Is<Ident>(n)) {
            auto v = id->vdef;
            if (!v || v->componentowner) return false;
            if (v == elemref) return Element(a);
            if (auto it = aliases.find(v); it != aliases.end()) return Through(it->second, a);
            if (declared.count(v)) return false;
            for (auto guard = 0; guard < 16; guard++) {
                auto it = b.boundarr.find(v);
                if (it == b.boundarr.end()) break;
                v = it->second;
            }
            a.root = v;
            return true;
        }
        if (auto se = Is<SliceExpr>(n)) {
            if (se->lo_from_end || !Through(se->obj, a)) return false;
            if (se->lo) a.off = a.off.ok ? AddMul(LinOf(se->lo), a.off, 1) : Lin {};
            return true;
        }
        auto d = Is<Dot>(n);
        auto ix = Is<Index>(n);
        if (!d && !ix) return false;
        auto ot = Pointee((d ? d->obj : ix->obj)->exprtype);
        if (!ot || !Through(d ? d->obj : ix->obj, a)) return false;
        if (d) {
            // Fields of a variant may lie over another variant's.
            if (!d->IsField() || d->fieldidx < 0 || ot->kind != TY_STRUCT || !BCE::FieldTypeOf(d))
                return false;
            a.steps.push_back({ ST_FIELD, d->fieldidx, {} });
        } else {
            if (ot->kind != TY_ARRAY && ot->kind != TY_SLICE) return false;
            PushIndex(a, LinOf(ix->idx));
        }
        if (BCE::ReadsStoredRef(n)) a.steps.push_back({ ST_DEREF, -1, {} });
        return true;
    }

    // The element of the sequence walked that this iteration has.
    bool Element(Access &a) {
        auto st = Pointee(f->iter->exprtype);
        if (!st || (st->kind != TY_ARRAY && st->kind != TY_SLICE) || !Through(f->iter, a)) return false;
        Lin l;
        l.ok = true;
        l.k = 1;
        PushIndex(a, l);
        auto et = st->kind == TY_ARRAY ? st->arr->sub : st->sub;
        if (et && (et->kind == TY_REF || et->kind == TY_SLICE)) a.steps.push_back({ ST_DEREF, -1, {} });
        return true;
    }

    // The type of the scalar n names in storage, null where unknown. A read's
    // own type is the one its use converted it to.
    static TypeExpr *StoredType(Node *n) {
        TypeExpr *t = nullptr;
        if (auto id = Is<Ident>(n)) {
            t = id->vdef ? id->vdef->type : nullptr;
        } else if (auto d = Is<Dot>(n)) {
            t = BCE::FieldTypeOf(d);
        } else if (auto ix = Is<Index>(n)) {
            auto st = Pointee(ix->obj->exprtype);
            if (st && st->kind == TY_ARRAY) t = st->arr->sub;
            else if (st && st->kind == TY_SLICE) t = st->sub;
        }
        t = Pointee(t);
        return t && IsScalar(t) ? t : nullptr;
    }

    // A scalar read or written at n. A path that names no storage known here
    // stands for any (Access::root), which only a type tells apart.
    void Note(Node *n, bool store) {
        Access a;
        a.off = Const(0);
        if (!Through(n, a)) a = Access {};
        a.n = n;
        a.leaf = StoredType(n);
        a.store = store;
        accesses.push_back(std::move(a));
        stores = stores || store;
    }

    // ------------------------------------------------------------------
    // The body.

    vector<SFunction *> inlined;     // The calls spliced in around the node walked.

    void Prescan(Node *n) {
        if (!n) return;
        if (auto a = Is<Assign>(n)) {
            if (auto id = Is<Ident>(a->lval); id && !a->pointee) assigned.insert(id->vdef);
        } else if (auto i = Is<IncDec>(n)) {
            if (auto id = Is<Ident>(i->lval); id && id->vdef && id->vdef->type &&
                                              id->vdef->type->kind != TY_REF)
                assigned.insert(id->vdef);
        } else if (auto vd = Is<VarDecl>(n)) {
            for (auto d : vd->defs) declared.insert(d);
        }
        n->Children([&](Node *ch) { Prescan(ch); });
    }

    // The indices and slice bounds on a path, which are computed as any other
    // value is. The references and slices it goes through are loaded too, but
    // from slots no scalar store can write.
    bool WalkPath(Node *n) {
        if (Is<Ident>(n)) return true;
        if (auto d = Is<Dot>(n)) {
            if (!d->IsField()) return No("it computes a value where a path is expected");
            return WalkPath(d->obj);
        }
        if (auto ix = Is<Index>(n)) return WalkPath(ix->obj) && Walk(ix->idx);
        if (auto u = Is<Unary>(n); u && u->op == T_BITAND) return WalkPath(u->child);
        if (auto se = Is<SliceExpr>(n)) return WalkPath(se->obj) && Walk(se->lo) && Walk(se->hi);
        return No(cat("it reaches storage through ", Quote(n)));
    }

    bool Load(Node *n) {
        if (!IsScalar(n->exprtype)) return No(cat("it copies ", Quote(n), ", which is no scalar"));
        Note(n, false);
        return WalkPath(n);
    }

    bool Store(Node *lval) {
        auto t = Pointee(lval->exprtype);
        if (!IsScalar(t)) return No(cat("it stores into ", Quote(lval), ", which is no scalar"));
        Note(lval, true);
        return WalkPath(lval);
    }

    bool Write(Node *lval) {
        auto id = Is<Ident>(lval);
        if (!id || !id->vdef) return Store(lval);
        auto v = id->vdef;
        if (v->type && v->type->kind == TY_REF) return Store(lval);
        if (!declared.count(v))
            return No(cat("it writes ", v->name, ", which outlives an iteration"));
        return true;
    }

    bool Declare(VarDecl *vd) {
        if (vd->defs.size() != 1 || vd->inits.size() > 1) return No("it declares several variables at once");
        auto v = vd->defs[0];
        auto init = vd->inits.empty() ? nullptr : vd->inits[0];
        if (!v || !v->type) return No("it declares a variable of no type known here");
        if (v->type->kind == TY_REF) {
            if (!init || assigned.count(v)) return No(cat("it rebinds the reference ", v->name));
            aliases[v] = init;
            return WalkPath(init);
        }
        if (!IsScalar(v->type)) return No(cat("its local ", v->name, " is no scalar"));
        // One that a reference or a nested function reaches lives in memory.
        if (v->captured || b.addrof.count(v))
            return No(cat("its local ", v->name, " is reached through a reference"));
        if (!assigned.count(v)) lets[v] = init;
        return Walk(init);
    }

    bool Walk(Node *n) {
        if (!n) return true;
        if (Is<IntLit>(n) || Is<FltLit>(n) || Is<BoolLit>(n) || Is<Continue>(n)) return true;
        if (auto id = Is<Ident>(n)) {
            auto v = id->vdef;
            if (id->genericint) return true;
            if (!v || !v->type) return No("it names a variable of no type known here");
            if (v->type->kind == TY_REF) return Load(n);
            return IsScalar(v->type) || No(cat("it copies ", v->name, ", which is no scalar"));
        }
        if (auto d = Is<Dot>(n)) {
            if (d->IsField()) return Load(n);
            if (d->variantconst) return No(cat("it uses ", Quote(n), ", which is no scalar"));
            return WalkPath(d->obj);
        }
        if (Is<Index>(n)) return Load(n);
        if (auto u = Is<Unary>(n)) return u->op == T_BITAND ? Load(n) : Walk(u->child);
        if (auto bn = Is<Binary>(n)) return Walk(bn->left) && Walk(bn->right);
        if (auto ac = Is<AsCast>(n)) return Walk(ac->child);
        if (auto ie = Is<IfExpr>(n)) return Walk(ie->cond) && Walk(ie->thenb) && Walk(ie->elseb);
        if (auto bl = Is<Block>(n)) {
            for (auto st : bl->stmts) if (!Walk(st)) return false;
            return Walk(bl->tail);
        }
        if (auto ib = Is<InlineBlock>(n)) {
            inlined.push_back(ib->sf);
            auto ok = Walk(ib->body);
            inlined.pop_back();
            return ok;
        }
        if (auto r = Is<Return>(n)) {
            if (r->finishes || std::find(inlined.begin(), inlined.end(), r->target) == inlined.end())
                return No("it may leave the loop");
            for (auto v : r->vals) if (!Walk(v)) return false;
            return true;
        }
        if (auto vd = Is<VarDecl>(n)) return Declare(vd);
        if (auto a = Is<Assign>(n)) return Write(a->lval) && Walk(a->rhs);
        if (auto i = Is<IncDec>(n)) return Write(i->lval);
        if (auto c = Is<Call>(n)) return WalkCall(c);
        if (Is<ForLoop>(n) || Is<While>(n) || Is<LoopExpr>(n)) return No("it holds a loop");
        if (Is<Break>(n)) return No("it may leave the loop");
        return No(cat("it holds ", Quote(n)));
    }

    // An extern fn declared pure reads and writes nothing but its arguments,
    // and an assert only reads: neither orders two iterations.
    bool WalkCall(Call *c) {
        auto pure = c->builtin == B_ASSERT ||
                    (c->builtin < 0 && c->spec && c->spec->sf->isextern && c->spec->sf->ispure &&
                     c->dispatch.empty() && !c->fvbody && IsScalar(c->exprtype));
        if (!pure) {
            string callee;
            if (c->builtin >= 0) callee = builtindefs[c->builtin].name;
            else if (c->spec) callee = c->spec->sf->name;
            else callee = "a function";
            return No(cat("it calls ", callee));
        }
        for (auto a : c->ArgNodes()) if (!Walk(a)) return false;
        return true;
    }

    // ------------------------------------------------------------------
    // Whether two accesses in different iterations can name one scalar.

    static int Bytes(TypeExpr *t) {
        if (t->kind == TY_INT) return IntBits(t->intstorage) / 8;
        if (t->kind == TY_FLT) return t->fltstorage == FS_F32 ? 4 : 8;
        return 1;
    }

    // Storage holds values of one scalar type. Bytes are the exception: a view
    // of an array's bytes (`bytes_of`) lies over elements of any.
    static bool TypesApart(TypeExpr *x, TypeExpr *y) {
        if (!x || !y || Bytes(x) < 2 || Bytes(y) < 2) return false;
        if (x->kind != y->kind) return true;
        return x->kind == TY_INT ? x->intstorage != y->intstorage : x->fltstorage != y->fltstorage;
    }

    bool StorageApart(VarDef *x, VarDef *y) {
        auto [kx, ux] = b.UltOf(x);
        auto [ky, uy] = b.UltOf(y);
        // Static and const data is never written, and one of the two is a store.
        if (kx == BCE::UK_STATIC || ky == BCE::UK_STATIC) return true;
        if (!ux || !uy) return false;
        if ((ux->type && ux->type->cq) || (uy->type && uy->type->cq)) return ux != uy;
        if (kx == BCE::UK_OWNED && ky == BCE::UK_OWNED) return ux != uy;
        auto handed = [&](VarDef *cls, VarDef *v) {
            return b.ownclasses.count(cls) && b.OwnerTarget(v).kind == BCE::TG_OWN;
        };
        if (kx == BCE::UK_OWNED) return handed(uy, ux);
        if (ky == BCE::UK_OWNED) return handed(ux, uy);
        return b.ClassesApart(ux, uy);
    }

    uint64_t MaxDistance() const {
        if (f->iterkind == IK_ARRAY || f->iterkind == IK_SLICE) return BCE::LENMAX - 1;
        auto bits = IntBits(f->vdef->type->intstorage);
        if (bits < 64) return (uint64_t(1) << bits) - 1;
        auto r = Is<RangeExpr>(f->iter);
        int64_t lo = 0;
        if (r) {
            auto lit = Is<IntLit>(r->lo);
            if (!lit || lit->uns) return UINT64_MAX;
            lo = lit->val;
        }
        auto end = r ? r->hi : f->iter;
        if (auto hi = Is<IntLit>(end); hi && !hi->uns)
            return hi->val > lo ? (uint64_t)hi->val - (uint64_t)lo - 1 : 0;
        if (auto d = Is<Dot>(end); d && (d->member == B_LEN || d->member == B_CAP) && lo >= 0)
            return BCE::LENMAX - 1;
        return UINT64_MAX;
    }

    // Two indices can coincide when k * (i - j) + d is zero modulo 2^64
    // (§6.2). An odd k is invertible. Otherwise use ordinary divisibility
    // only where the difference cannot span a full wrap.
    bool IndicesApart(int64_t k, int64_t d) const {
        if (!k) return d != 0;
        if (!d && (k & 1)) return true;
        if (d && d % k == 0) return false;
        return MaxDistance() <= (UINT64_MAX - (uint64_t)std::abs(d)) / (uint64_t)std::abs(k);
    }

    // Two paths from one variable, compared a step at a time from there. Once
    // a stored reference is followed they are the same storage only where the
    // paths up to it were one slot in every iteration: two slots may hold one
    // reference.
    bool PathsApart(const Access &x, const Access &y) const {
        auto oneslot = true;
        for (size_t i = 0; i < x.steps.size() && i < y.steps.size(); i++) {
            auto &p = x.steps[i], &q = y.steps[i];
            if (p.kind != q.kind) return false;
            auto last = !x.Derefs(i + 1) && !y.Derefs(i + 1);
            if (p.kind == ST_DEREF) {
                if (!oneslot) return false;
            } else if (p.kind == ST_FIELD) {
                if (p.field != q.field) {
                    if (last) return true;
                    oneslot = false;
                }
            } else if (!p.at.Same(q.at)) {
                oneslot = false;
            } else {
                auto d = p.at.c - q.at.c;
                if (last && IndicesApart(p.at.k, d)) return true;
                if (p.at.k || d) oneslot = false;
            }
        }
        return false;
    }

    bool Apart(const Access &x, const Access &y) {
        if (TypesApart(x.leaf, y.leaf)) return true;
        if (!x.root || !y.root) return false;
        if (x.root == y.root) return PathsApart(x, y);
        return !x.Derefs() && !y.Derefs() && StorageApart(x.root, y.root);
    }

    bool Judge() {
        if (!b.judging || b.judging->sf->iscoro) return No("it runs in a coroutine or an initializer");
        if (f->iterkind != IK_RANGE && f->iterkind != IK_COUNT && f->iterkind != IK_ARRAY &&
            f->iterkind != IK_SLICE)
            return No("it walks no range, count or array");
        Prescan(f->body);
        for (auto v : { f->vdef, f->idxdef })
            if (v && (v->captured || v->refwrite || assigned.count(v) || b.addrof.count(v)))
                if (!(v == f->vdef && f->byref)) return No(cat("its variable ", v->name, " may be written"));
        if (f->iterkind == IK_RANGE || f->iterkind == IK_COUNT) {
            counter = f->vdef;
        } else {
            counter = f->idxdef;
            if (!f->vdef || !f->vdef->type) return No("it binds no element");
            if (f->vdef->type->kind == TY_REF) {
                elemref = f->vdef;
            } else {
                if (!IsScalar(f->vdef->type)) return No(cat("it copies each element into ", f->vdef->name));
                Access a;
                a.off = Const(0);
                if (!Element(a)) a = Access {};
                a.n = f->iter;
                auto st = Pointee(f->iter->exprtype);
                a.leaf = st && st->kind == TY_ARRAY ? st->arr->sub : st && st->kind == TY_SLICE ? st->sub : nullptr;
                accesses.push_back(std::move(a));
            }
            if (!WalkPath(f->iter)) return false;
        }
        if (!Walk(f->body)) return false;
        for (auto &s : accesses) {
            if (!s.store) continue;
            for (auto &x : accesses) {
                if (Apart(s, x)) continue;
                if (&s == &x)
                    return No(cat("two iterations may store into one ", Quote(s.n)));
                return No(cat("its store into ", Quote(s.n), " may reach what another iteration ",
                              x.store ? "stores into " : "reads at ", Quote(x.n)));
            }
        }
        return true;
    }
};

inline void BCE::JudgeLoop(ForLoop *f) {
    if (mode != M_JUDGE || probing || f->par || f->suspends) return;
    LoopDeps d(*this, f);
    auto ok = d.Judge();
    // A loop that stores nothing gives the C compiler nothing to ask.
    if (ok && !d.stores) return;
    f->indep = ok;
    loops.push_back({ judging, f, std::move(d.why) });
    auto &e = loopout[{ f->line.fileidx, f->line.line }];
    if (ok) e.first++;
    else e.second++;
}

}  // namespace goose
