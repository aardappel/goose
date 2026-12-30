// Goose compiler — the typechecker's tracking of a `var` array or struct of
// plain numbers that is filled in place (definitions of TypeCheck members,
// typecheck.h): §4.4. Until such a local is assigned, its elements and fields
// may be written, and those that every path has written (Fill) may be read.
// One whose every slot is written that way is assigned.
//
// What is written is flow state, saved and joined with definite assignment
// (FlowState::fills): the slots at constant indices, and at the index a `for`
// counts, which where the loop ends become the slots of its whole range
// (EndFillLoop). What is written stays written, so a loop's head finds what
// its entry had. A read of what earlier iterations wrote, as in
// `w[i] = w[i - 16] + 1`, comes ahead of the write that every iteration makes,
// so it is judged where the loop ends (FillNeed).
//
// A body starts with none of what its callers filled of the locals it names
// outside its activation (§7.5), since its check stands for other calls too.
#pragma once

namespace goose {

// Indices, factors and ranges are below this, so that no sum of their
// products wraps.
inline constexpr int64_t MAXFILLINDEX = int64_t(1) << 28;

// The identifier the path n starts at, if it is one.
inline Ident *TypeCheck::PathStart(Node *n) {
    for (;;) {
        if (auto d = Is<Dot>(n)) n = d->obj;
        else if (auto ix = Is<Index>(n)) n = ix->obj;
        else return Is<Ident>(n);
    }
}

// Whether a local of type t may be filled in place.
inline bool TypeCheck::FilledInPlace(TypeExpr *t) {
    return t && (t->kind == TY_ARRAY || t->kind == TY_STRUCT) && SafeUninitAccess(t);
}

inline void TypeCheck::NotFilled(VarDef *vd, Node *at) {
    Error(at, cat("variable ", vd->name, " may be used before it is assigned: ",
                  vd->type->kind == TY_ARRAY
                      ? "its elements count as written where every path writes them at constant "
                        "indices, or at the index of a `for` over a constant range (§4.4); "
                        "`[0; n]` writes them all at once"
                      : "its fields count as written where every path writes them (§4.4)"));
}

// The slot index n is at, as a sum of constants and of loop binders times
// constant factors. False for any other index.
inline bool TypeCheck::FillIndex(Node *n, FillSlots &s) {
    s = {};
    auto constant = [&](int64_t v) {
        if (v <= -MAXFILLINDEX || v >= MAXFILLINDEX) return false;
        s.lo = v;
        s.hi = v + 1;
        return true;
    };
    if (auto i = Is<IntLit>(n)) return !i->fixedtype && !i->uns && constant(i->val);
    if (auto id = Is<Ident>(n)) {
        auto vd = LookupVar(id->name, id->ns);
        if (!vd) {
            const FnValBind *fb;
            auto t = LookupTypeParam(id->name, fb);
            return t && t->kind == TY_CONSTARG && constant(t->constarg);
        }
        for (auto &l : cur.fillloops) {
            if (l.binder != vd) continue;
            s.terms = { { vd, 1 } };
            s.hi = 1;
            return !vd->refwrite;
        }
        if (vd->isvar || !(vd->constlit || vd->constknown) || vd->constflt || vd->constnot ||
            vd->constuns || !vd->type || !IsIntT(vd->type))
            return false;
        // No writable reference changes a `const`, nor what a compile-time
        // size relies on already (RelyOnConstant).
        for (auto d = vd; d; d = d->constfrom)
            if (d->refwrite || (!d->constuse && !(d->type && d->type->cq))) return false;
        return constant(vd->constval);
    }
    if (auto d = Is<Dot>(n)) {
        auto id = d->name == "len" ? Is<Ident>(d->obj) : nullptr;
        auto vd = id ? LookupVar(id->name, id->ns) : nullptr;
        return vd && vd->type && IsArrayKind(vd->type, A_FIXED) &&
               constant(ArraySize(vd->type->arr));
    }
    auto b = Is<Binary>(n);
    if (!b || (b->op != T_PLUS && b->op != T_MINUS && b->op != T_MUL)) return false;
    FillSlots l, r;
    if (!FillIndex(b->left, l) || !FillIndex(b->right, r)) return false;
    // Arithmetic on a narrower type may wrap before the index is taken.
    for (auto side : { b->left, b->right }) {
        auto id = Is<Ident>(side);
        auto vd = id ? LookupVar(id->name, id->ns) : nullptr;
        if (vd && IntBits(vd->type->intstorage) < 64) return false;
    }
    auto factor = b->op == T_MINUS ? -1 : 1;
    if (b->op == T_MUL) {
        if (!l.terms.empty()) std::swap(l, r);
        if (!l.terms.empty()) return false;
        factor = (int)l.lo;
        l.lo = 0;
    }
    for (auto &[v, k] : r.terms) {
        auto it = find_if(l.terms.begin(), l.terms.end(),
                          [&, v = v](auto &t) { return t.first == v; });
        if (it == l.terms.end()) it = l.terms.insert(it, { v, 0 });
        it->second += factor * k;
    }
    erase_if(l.terms, [](auto &t) { return !t.second; });
    // One order for each sum: an outer loop's binder first.
    sort(l.terms.begin(), l.terms.end(),
         [](auto &x, auto &y) { return x.first->depth < y.first->depth; });
    for (auto &t : l.terms) if (std::abs(t.second) >= MAXFILLINDEX) return false;
    s.terms = l.terms;
    return constant(l.lo + factor * r.lo);
}

// Makes the path n of a local not assigned yet into f, with `root` the
// identifier that names it, and gives the type of what n names: null where n
// is no such path. An index the checker cannot follow may be any, which
// clears `exact`.
inline TypeExpr *TypeCheck::FillPath(Node *n, Fill &f, Ident *&root, bool &exact) {
    if (auto id = Is<Ident>(n)) {
        auto vd = id->bound ? id->bound : LookupVar(id->name, id->ns);
        if (!vd || vd->assigned || vd->isglobal || !vd->isvar || !FilledInPlace(vd->type))
            return nullptr;
        f.var = vd;
        root = id;
        exact = true;
        return vd->type;
    }
    FillSlots s;
    TypeExpr *t = nullptr;
    if (auto d = Is<Dot>(n)) {
        t = FillPath(d->obj, f, root, exact);
        if (!t || t->kind != TY_STRUCT) return nullptr;
        auto inst = GetStructInst(t);
        t = nullptr;
        for (size_t i = 0; i < inst->st->fields.size(); i++) {
            auto &fd = inst->st->fields[i];
            if (fd.ispad) continue;
            if (fd.name == d->name) {
                s.lo = s.size;
                s.hi = s.lo + 1;
                t = inst->ftypes[i];
            }
            s.size++;
        }
    } else if (auto ix = Is<Index>(n)) {
        t = FillPath(ix->obj, f, root, exact);
        if (!t || !IsArrayKind(t, A_FIXED)) return nullptr;
        auto size = ArraySize(t->arr);
        if (!FillIndex(ix->idx, s)) {
            s = {};
            s.hi = size;
            exact = false;
        }
        s.size = size;
        t = t->arr->sub;
    }
    if (t) f.path.push_back(std::move(s));
    return t;
}

inline bool TypeCheck::CountsBy(const FillSlots &s, const FillLoop &l) {
    for (auto &t : s.terms) if (t.first == l.binder) return true;
    return false;
}

// Widens s to what it is over all iterations of l, and gives how far apart
// two iterations next to each other are: 0 where s does not count by l.
inline int64_t TypeCheck::SpanLoop(FillSlots &s, const FillLoop &l) {
    for (size_t i = 0; i < s.terms.size(); i++) {
        auto [v, k] = s.terms[i];
        if (v != l.binder) continue;
        s.lo += min(k * l.lo, k * (l.hi - 1));
        s.hi += max(k * l.lo, k * (l.hi - 1));
        s.terms.erase(s.terms.begin() + i);
        return std::abs(k);
    }
    return 0;
}

// Whether every slot of a that there is lies in b.
inline bool TypeCheck::FillWithin(FillSlots a, const FillSlots &b) {
    for (auto &l : cur.fillloops) {
        if (!CountsBy(b, l)) SpanLoop(a, l);
    }
    if (a.terms != b.terms) return false;
    // An index out of range reads nothing.
    if (a.terms.empty()) {
        a.lo = max(a.lo, int64_t(0));
        a.hi = min(a.hi, a.size);
    }
    return a.lo >= b.lo && a.hi <= b.hi;
}

inline bool TypeCheck::IsFilled(const vector<Fill> &fills, const Fill &f) {
    for (auto &w : fills) {
        if (w.var != f.var || w.path.size() > f.path.size()) continue;
        auto all = true;
        for (size_t i = 0; i < w.path.size() && all; i++) all = FillWithin(f.path[i], w.path[i]);
        if (all) return true;
    }
    return false;
}

// Adds f to what is filled, as one with any that continues it in one step.
// True where that makes it the whole variable.
inline bool TypeCheck::AddFill(vector<Fill> &fills, Fill f) {
    for (;;) {
        while (!f.path.empty()) {
            auto &s = f.path.back();
            if (!s.terms.empty() || s.lo > 0 || s.hi < s.size) break;
            f.path.pop_back();
        }
        if (f.path.empty()) return true;
        if (IsFilled(fills, f)) return false;
        auto next = find_if(fills.begin(), fills.end(), [&](const Fill &w) {
            if (w.var != f.var || w.path.size() != f.path.size()) return false;
            auto differ = 0;
            for (size_t k = 0; k < f.path.size(); k++) {
                auto &a = w.path[k];
                auto &b = f.path[k];
                if (a == b) continue;
                if (differ++ || a.terms != b.terms || a.lo > b.hi || b.lo > a.hi) return false;
            }
            return true;
        });
        if (next == fills.end()) {
            fills.push_back(std::move(f));
            return false;
        }
        for (size_t k = 0; k < f.path.size(); k++) {
            f.path[k].lo = min(f.path[k].lo, next->path[k].lo);
            f.path[k].hi = max(f.path[k].hi, next->path[k].hi);
        }
        fills.erase(next);
    }
}

inline void TypeCheck::NoteFill(Fill f) {
    auto vd = f.var;
    if (AddFill(cur.fills, std::move(f))) vd->assigned = vd->maybeassigned = true;
}

// The path n was assigned.
inline void TypeCheck::NoteFillWrite(Node *n) {
    Fill f;
    Ident *root = nullptr;
    auto exact = false;
    if (FillPath(n, f, root, exact) && exact) NoteFill(std::move(f));
}

// The identifier of a local not assigned yet that the path n, which is read,
// starts at, where the part n names is written: null where it is not known to
// be. The `.len` of a fixed array reads none of it.
inline Ident *TypeCheck::FilledRoot(Node *n) {
    if (!fillused) return nullptr;
    Fill f;
    Ident *root = nullptr;
    auto exact = false;
    if (auto d = Is<Dot>(n); d && d->name == "len") {
        auto t = FillPath(d->obj, f, root, exact);
        if (t && IsArrayKind(t, A_FIXED)) return root;
        f = {};
    }
    if (!FillPath(n, f, root, exact) || f.path.empty()) return nullptr;
    // A step on the way of a path judged already.
    if (root == cur.filledroot) return root;
    return IsFilled(cur.fills, f) || AwaitFill({ f, n }, cur.fillloops.size()) ? root : nullptr;
}

// Leaves a read to the end of the innermost of the first `loops` loops that
// it counts by. False where there is none.
inline bool TypeCheck::AwaitFill(const FillNeed &need, size_t loops) {
    while (loops-- > 0) {
        auto &l = cur.fillloops[loops];
        for (auto &s : need.fill.path)
            if (CountsBy(s, l)) {
                l.needs.push_back(need);
                return true;
            }
    }
    return false;
}

// Whether what an iteration of l reads was written before it: by the earlier
// iterations, each of which leaves `each` written, and below the first slot
// they write, before the loop (cur.fills).
inline bool TypeCheck::FilledEarlier(const Fill &read, const FillLoop &l,
                                     const vector<Fill> &each) {
    // Declared in the loop's body, it is another variable in each iteration.
    if (read.var->depth >= l.binder->depth) return false;
    const vector<pair<VarDef *, int64_t>> counted = { { l.binder, 1 } };
    auto step = read.path.size();
    for (size_t k = 0; k < read.path.size(); k++)
        if (read.path[k].terms == counted) step = k;
    if (step == read.path.size()) return false;
    auto &r = read.path[step];
    for (auto &w : each) {
        if (w.var != read.var || w.path.size() > read.path.size() || w.path.size() <= step ||
            w.path[step].terms != counted || r.hi >= w.path[step].hi)
            continue;
        auto all = true;
        for (size_t k = 0; k < w.path.size() && all; k++)
            all = k == step || (!CountsBy(w.path[k], l) && FillWithin(read.path[k], w.path[k]));
        if (!all) continue;
        auto before = read;
        auto &b = before.path[step];
        b.terms.clear();
        b.lo = max(l.lo + r.lo, int64_t(0));
        b.hi = l.lo + max(w.path[step].lo, r.hi);
        if (b.lo >= b.hi || IsFilled(cur.fills, before)) return true;
    }
    return false;
}

inline void TypeCheck::BeginFillLoop(ForLoop *x) {
    FillLoop l;
    l.par = x->par != 0;
    FillSlots lo, hi;
    auto r = Is<RangeExpr>(x->iter);
    auto t = x->iter->exprtype;
    if (t && t->kind == TY_REF) t = t->ref->sub;
    if (x->iterkind == IK_ARRAY && IsArrayKind(t, A_FIXED)) {
        if (ArraySize(t->arr) < MAXFILLINDEX) l.hi = ArraySize(t->arr);
    } else if ((x->iterkind == IK_RANGE || x->iterkind == IK_COUNT) &&
               (!r || FillIndex(r->lo, lo)) && FillIndex(r ? r->hi : x->iter, hi) &&
               lo.terms.empty() && hi.terms.empty() && lo.lo < hi.lo) {
        l.lo = lo.lo;
        l.hi = hi.lo;
    }
    cur.fillloops.push_back(std::move(l));
}

// The innermost loop ran, each iteration to one of sc's back edges, and the
// flow is as its head finds it: what every iteration left written is written
// where it ends after the last. A break may leave it at any.
inline void TypeCheck::EndFillLoop(Scope &sc) {
    auto l = std::move(cur.fillloops.back());
    cur.fillloops.pop_back();
    auto &each = sc.backedge.fills;
    for (auto &need : l.needs) {
        // The iterations of a marked loop run in any order (§11.3).
        if (!l.par && FilledEarlier(need.fill, l, each)) continue;
        auto outer = need;
        for (auto &s : outer.fill.path) SpanLoop(s, l);
        if (!AwaitFill(outer, cur.fillloops.size())) NotFilled(need.fill.var, need.at);
    }
    auto counts = [&](const Fill &f) {
        for (auto &s : f.path) if (CountsBy(s, l)) return true;
        return false;
    };
    erase_if(sc.breakflow.fills, counts);
    for (auto f : each) {
        if (!counts(f)) continue;
        auto spans = 0;
        auto meet = true;
        for (auto &s : f.path) {
            auto width = s.hi - s.lo;
            auto apart = SpanLoop(s, l);
            if (apart) spans++;
            meet = meet && apart <= width;
        }
        if (spans == 1 && meet) NoteFill(std::move(f));
    }
}

// What is filled on both of two paths that meet.
inline vector<TypeCheck::Fill> TypeCheck::JoinFills(const FlowState &a, const FlowState &b) {
    if (!a.reachable || a.fills == b.fills) return b.fills;
    if (!b.reachable) return a.fills;
    auto assigned = [](const FlowState &f, VarDef *v) {
        for (auto &e : f.locals) if (e.var == v) return e.state.assigned;
        return false;
    };
    vector<Fill> both;
    for (auto &g : b.fills) if (assigned(a, g.var)) AddFill(both, g);
    for (auto &f : a.fills) {
        if (assigned(b, f.var)) { AddFill(both, f); continue; }
        for (auto &g : b.fills) {
            if (g.var != f.var) continue;
            auto part = f.path.size() > g.path.size() ? f : g;
            auto &other = f.path.size() > g.path.size() ? g : f;
            auto some = true;
            for (size_t k = 0; k < other.path.size() && some; k++) {
                auto &s = part.path[k];
                auto &o = other.path[k];
                if (s.terms == o.terms) {
                    s.lo = max(s.lo, o.lo);
                    s.hi = min(s.hi, o.hi);
                    some = s.lo < s.hi;
                } else if (FillWithin(o, s)) {
                    s = o;
                } else {
                    some = FillWithin(s, o);
                }
            }
            if (some) AddFill(both, part);
        }
    }
    return both;
}

}  // namespace goose
