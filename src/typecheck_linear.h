// Goose compiler — the typechecker's rules for linear values (definitions of
// TypeCheck members, typecheck.h): docs/design/ownership.md. A `linear` value
// carries an obligation: it is not copied, and exactly one consumer takes it
// before it dies. Nothing here reaches codegen but the two builtins that
// write storage (take, replace) and a move out of a struct variable, which
// leaves its linear fields empty (Ident::linearmove).
//
// The obligation is flow state of the variable holding the value
// (VarDef::lin), saved, restored and joined with definite assignment
// (FlowState): held, claimed by a `defer`, consumed, or mixed where the
// paths to a point disagree, which is an error at the join. A value no
// variable holds yet (a call's result, a literal) is on a list its statement
// must leave empty (BodyState::linearfresh). A destination whose type holds an
// obligation takes it (CheckValue): a parameter, a result, a field of a
// literal, a declaration. Any other use of a linear value borrows it as its
// plain type (FitsAt).
//
// Storage that is no variable of its own -- a field reached through a
// reference, an element, a global -- holds a live obligation or an empty
// value at all times, and gives one up only through take() and replace(),
// which leave it empty or refilled. What the checker knows of it is which
// linear fields of a struct are empty (LinearFlow::empty), for the two places that
// ask: the end of a struct variable's scope, and the end of a `trusted fn`,
// where a linear handle's claim ends and what it points at must hold nothing.
#pragma once

namespace goose {

inline bool TypeCheck::LinearTracked(TypeExpr *t) {
    if (!t) return false;
    if (t->lq) return true;
    return t->kind == TY_STRUCT && !t->struc->st->isroot && HoldsLinear(t);
}

// The struct whose linear fields a variable of type t answers for: the one it
// is, or the one a linear reference, or a borrow of one, points at. Null where
// there is none.
inline TypeExpr *TypeCheck::LinearPointee(TypeExpr *t) {
    if (t->kind == TY_REF && t->ref->lenstorage < 0) t = t->ref->sub;
    if (t->kind != TY_STRUCT || t->struc->st->isroot) return nullptr;
    return GetStructInst(t)->holdslinear ? t : nullptr;
}

inline void TypeCheck::LinearLeaves(TypeExpr *t, const string &prefix, vector<LinearLeaf> &out) {
    auto inst = GetStructInst(t);
    for (size_t i = 0; i < inst->st->fields.size(); i++) {
        auto &f = inst->st->fields[i];
        if (f.ispad) continue;
        auto ft = inst->ftypes[i];
        auto path = cat(prefix, ".", f.name);
        if (ft->lq) out.push_back({ path, ft });
        else if (LinearPointee(ft) && ft->kind == TY_STRUCT) LinearLeaves(ft, path, out);
    }
}

// The bits of every linear field of the struct a variable of type t answers
// for: all of them set is that struct holding nothing.
inline uint32_t TypeCheck::LinearLeafMask(TypeExpr *t) {
    auto st = LinearPointee(t);
    if (!st) return 0;
    vector<LinearLeaf> leaves;
    LinearLeaves(st, {}, leaves);
    if (leaves.size() > MAXLINEARLEAVES)
        Error(t->line, cat("struct ", TypeStr(st), " has more than ", (int64_t)MAXLINEARLEAVES,
                           " linear fields, which the checker does not track; group some in a "
                           "struct stored in a pool of its own"));
    return leaves.size() == MAXLINEARLEAVES ? ~0u : (1u << leaves.size()) - 1;
}

// The linear fields of the struct of type t that the literal n builds leaves
// empty, as bits (LinearLeaves): one it gives no value, a null or a []. Zero
// for any other expression, of which nothing is known.
inline uint32_t TypeCheck::LitEmptyLeaves(Node *n, TypeExpr *t) {
    auto bit = 0;
    uint32_t mask = 0;
    auto count = [&](TypeExpr *st) {
        vector<LinearLeaf> leaves;
        LinearLeaves(st, {}, leaves);
        return (int)leaves.size();
    };
    auto empty = [&](Node *v) {
        if (!v || Is<NullLit>(v)) return true;
        if (auto al = Is<ArrayLit>(v)) return al->elems.empty() && !al->fillval && !al->capexpr;
        auto c = Is<Call>(v);
        return c && c->builtin == B_DEFAULT;
    };
    auto set = [&](int k) { if (k < (int)MAXLINEARLEAVES) mask |= 1u << k; };
    function<void(Node *, TypeExpr *)> walk = [&](Node *v, TypeExpr *st) {
        auto sl = Is<StructLit>(v);
        auto inst = GetStructInst(st);
        for (size_t i = 0; i < inst->st->fields.size(); i++) {
            if (inst->st->fields[i].ispad) continue;
            auto ft = inst->ftypes[i];
            auto fv = sl && sl->sinst == inst ? sl->InitFor((int)i) : nullptr;
            if (ft->lq) {
                if (sl && empty(fv)) set(bit);
                bit++;
            } else if (LinearPointee(ft) && ft->kind == TY_STRUCT) {
                if (sl && Is<StructLit>(fv)) {
                    walk(fv, ft);
                } else {
                    auto n = count(ft);
                    if (sl && empty(fv))
                        for (auto k = 0; k < n; k++) set(bit + k);
                    bit += n;
                }
            }
        }
    };
    if (auto st = LinearPointee(t); st && st == t && Is<StructLit>(n)) walk(n, st);
    return mask;
}

// Whether n is written as a value that holds nothing: a null, a [], a
// default.
inline bool TypeCheck::HoldsNothing(Node *n) {
    if (!n) return false;
    if (Is<NullLit>(n)) return true;
    if (auto al = Is<ArrayLit>(n)) return al->elems.empty() && !al->fillval && !al->capexpr;
    auto c = Is<Call>(n);
    return c && c->builtin == B_DEFAULT;
}

inline void TypeCheck::TrackLinear(VarDef *vd) {
    if (!vd->type || vd->isglobal || vd->istemp || vd->copybind) return;
    if (!LinearTracked(vd->type)) {
        if (vd->type->kind == TY_REF && LinearPointee(vd->type)) {
            linearused = true;
            vd->linearborrow = true;
            vd->lin = LinearFlow {};
        }
        return;
    }
    linearused = true;
    vd->linear = true;
    vd->lin = LinearFlow {};
    // One declared without a value holds nothing until it is assigned.
    if (!vd->assigned) vd->lin.state = LS_CONSUMED;
}

// Whether the code being checked is text of a `trusted fn`, a block written
// in one included: where an obligation may begin and end unchecked. The text
// is the innermost frame's, and a block's is the function it was written in.
inline bool TypeCheck::InTrusted() {
    for (auto i = frames.size(); i-- > 0;)
        if (frames[i].sf) return frames[i].sf->trusted;
    return false;
}

inline string TypeCheck::LinearWhere(const Node *at) {
    return at && at->line.line ? cat(" at ", Where(at->line)) : string();
}

inline LinearFlow TypeCheck::JoinLinear(const LinearFlow &a, const LinearFlow &b) {
    if (a.state == b.state && a.claim == b.claim) {
        auto r = a;
        r.empty = a.empty & b.empty;
        if (!r.at) r.at = b.at;
        return r;
    }
    // A variable known empty on one path is, beside one that may hold a
    // value, one that may: whatever takes it finds out which. Beside a
    // consumed one, whose bits are stale, it is as good as consumed.
    if (a.state == LS_EMPTY || b.state == LS_EMPTY) {
        auto &other = a.state == LS_EMPTY ? b : a;
        if (other.state != LS_MIXED) return other;
    }
    LinearFlow r;
    r.state = LS_MIXED;
    auto &from = a.state != LS_HELD ? a : b;
    r.at = from.at;
    // One mixed already keeps what made it so (CheckLoopPasses).
    r.claim = a.state == LS_MIXED ? a.claim : b.state == LS_MIXED ? b.claim : 0;
    return r;
}

// A use of a linear variable, which must hold its value: every mention but
// the assignment that gives it a new one.
inline void TypeCheck::UseLinear(VarDef *vd, const Node *at) {
    if (!vd->linear || !reachable) return;
    auto &o = vd->lin;
    if (o.state == LS_CONSUMED && o.at != at)
        Error(at, cat(vd->name, " was consumed", LinearWhere(o.at), " and holds nothing here: a "
                      "linear value belongs to whatever took it"));
    if (o.state == LS_MIXED)
        Error(at, cat(vd->name, " may have been consumed", LinearWhere(o.at),
                      o.claim < 0 ? ", in an earlier iteration of the loop around it"
                                  : ", on another path to here",
                      ": every path must leave a linear value held, or consumed"));
}

// vd's value passes to what `at` hands it to.
inline void TypeCheck::ConsumeVar(VarDef *vd, Node *at) {
    if (!reachable) return;
    // A struct's linear fields lie in storage a reference may still name: the
    // move leaves them empty, so that nothing reads its claims out of them
    // again. A return's local dies with the move.
    auto moved = [&] {
        if (auto id = Is<Ident>(at); id && !vd->type->lq)
            id->linearmove = !(inreturn && vd->ownerspec == frames.back().spec &&
                               !frames.back().isfunval);
    };
    auto &o = vd->lin;
    switch (o.state) {
        case LS_HELD: case LS_EMPTY: break;
        case LS_CONSUMED:
            Error(at, cat(vd->name, " was consumed", LinearWhere(o.at), " already: a linear value "
                          "is consumed once"));
        case LS_CLAIMED:
            Error(at, cat(vd->name, " is consumed here and again by the defer", LinearWhere(o.at),
                          ", which releases it when its block ends: keep one of the two"));
        case LS_MIXED:
            UseLinear(vd, at);
    }
    NoteDeferLinear(vd);
    o.state = LS_CONSUMED;
    o.empty = 0;
    o.claim = 0;
    o.at = at;
    moved();
}

// Whether n names storage that is no tracked variable of its own: a field,
// an element, a global, a borrow.
inline bool TypeCheck::LinearPlace(Node *n) {
    while (auto u = Is<Unary>(n)) {
        if (!u->synth) break;
        n = u->child;
    }
    if (auto id = Is<Ident>(n)) return !id->vdef || !id->vdef->linear;
    return Is<Dot>(n) || Is<Index>(n);
}

// The linear variable n names, if it is one: what a destination with no type
// written does not take over (CheckVarDecl, CheckInferredResult). Nothing at
// `let m = h` would say whether h moves, is borrowed or is copied, so each of
// the three is spelled; a value no variable holds yet can only move.
inline VarDef *TypeCheck::LinearVarNamed(Node *n) {
    while (auto u = Is<Unary>(n)) {
        if (!u->synth) break;
        n = u->child;
    }
    auto id = Is<Ident>(n);
    return id && id->vdef && id->vdef->linear ? id->vdef : nullptr;
}

// The value of n, which holds an obligation, passes to the destination that
// took it: a variable's is consumed, a fresh value's is the destination's
// from here on, and storage gives one up only through take(). `pointee`:
// the value is what the reference n denotes points at, which is storage.
inline void TypeCheck::ConsumeLinear(Node *n, bool pointee) {
    if (!reachable) return;
    linearused = true;
    auto inner = n;
    while (auto u = Is<Unary>(inner)) {
        if (!u->synth) break;
        inner = u->child;
    }
    if (auto id = Is<Ident>(inner); id && id->vdef && id->vdef->linear && !pointee) {
        ConsumeVar(id->vdef, inner);
        return;
    }
    if (pointee) {
        auto what = ExprStr(inner);
        Error(n, cat("what ", what, " refers to holds linear values and stays in its storage: a "
                     "read through a reference only borrows it; move it out with take(r), "
                     "where r is a plain reference to it, which leaves it empty"));
    }
    if (LinearPlace(inner)) {
        auto what = ExprStr(inner);
        Error(n, cat(what, " holds a linear value in storage, which a plain read only borrows: "
                           "move it out with take(", what, "), which leaves it empty"));
    }
    auto &f = cur.linearfresh;
    f.erase(remove(f.begin(), f.end(), n), f.end());
    if (inner != n) f.erase(remove(f.begin(), f.end(), inner), f.end());
}

// A local array whose elements hold linear values, or a root struct with a
// field that is one, must hold none where its scope ends (4.6 of the design
// note): there is no text per element there to consume what they hold. The
// one check `linear` adds at run time, written as the defer the program
// would write: `defer if xs.len != 0 { abort(...) }`, after the declaration.
inline void TypeCheck::GuardLinearArrays(VarDecl *decl, VarDef *d) {
    auto t = d->type;
    if (!t) return;
    if (IsPendingArray(t) && !blockpos.empty()) {
        auto &p = blockpos.back();
        scopes.back().pendingguards.push_back({ decl, d, p.block, p.idx });
        return;
    }
    vector<string_view> fields;
    auto whole = t->kind == TY_ARRAY && HoldsLinear(t->arr->sub);
    if (t->kind == TY_STRUCT && t->struc->st->isroot) {
        auto inst = GetStructInst(t);
        for (size_t i = 0; i < inst->st->fields.size(); i++)
            if (auto ft = inst->ftypes[i]; ft && ft->kind == TY_ARRAY && HoldsLinear(ft->arr->sub))
                fields.push_back(inst->st->fields[i].name);
    }
    if (!whole && fields.empty()) return;
    linearused = true;
    if (blockpos.empty()) Error(decl, "internal: a linear array declared outside a block");
    auto b = blockpos.back().block;
    auto idx = blockpos.back().idx;
    if (idx >= b->stmts.size() || b->stmts[idx] != decl)
        Error(decl, cat("an array of linear-holding elements (", d->name, ") is declared as a "
                        "statement of its own, with one name"));
    // A later pass of a loop, or round of a cycle, checks the same body.
    if (idx + 1 < b->stmts.size())
        if (auto df = Is<Defer>(b->stmts[idx + 1]); df && df->linearguard == d) return;
    auto line = decl->line;
    auto body = ast.New<Block>(line);
    auto check = [&](string_view field) {
        auto id = ast.New<Ident>(line, d->name);
        id->bound = d;
        Node *place = id;
        if (!field.empty()) place = ast.New<Dot>(line, place, field);
        auto len = ast.New<Dot>(line, place, "len");
        auto cond = ast.New<Binary>(line, T_NEQ, len, ast.New<IntLit>(line, 0));
        auto fail = ast.New<Call>(line, ast.New<Ident>(line, "::abort"));
        fail->args.push_back(ast.New<StrLit>(
            line, cat(d->name, field.empty() ? "" : ".", field, " still holds linear values where "
                      "its scope ends: pop each element, or release them all, before it does")));
        fail->implicit = true;
        auto then = ast.New<Block>(line);
        then->stmts.push_back(fail);
        body->stmts.push_back(ast.New<IfExpr>(line, cond, then, nullptr));
    };
    if (whole) check({});
    for (auto f : fields) check(f);
    auto df = ast.New<Defer>(line, body);
    df->linearguard = d;
    b->stmts.insert(b->stmts.begin() + (ptrdiff_t)idx + 1, df);
}

// A linear value a call or a literal made, which nothing holds yet.
inline void TypeCheck::NoteLinearFresh(Node *n, const Val &v) {
    // A call's results after the first reach only a declaration binding
    // them all: any other use drops them, and what they hold.
    if (auto c = Is<Call>(n); c && reachable && c->rettypes.size() > 1 && n != multidestnode)
        for (size_t i = 1; i < c->rettypes.size(); i++)
            if (HoldsLinear(c->rettypes[i]))
                Error(n, cat("result ", (int64_t)i + 1, " of this call is a ",
                             TypeStr(c->rettypes[i]), ", which is dropped here: bind every "
                             "result (let a, b = ...) and consume it"));
    if (!reachable || !v.type || v.isnull || v.emptyarr || v.lvalue || v.pointee) return;
    if (Is<Ident>(n) || Is<Dot>(n) || Is<Index>(n) || Is<Unary>(n)) return;
    if (!LinearTracked(v.type)) return;
    linearused = true;
    auto &f = cur.linearfresh;
    if (find(f.begin(), f.end(), n) == f.end()) f.push_back(n);
}

// The statement whose check began with `base` values pending has ended:
// one it made and nothing took was dropped.
inline void TypeCheck::NoLinearDropped(size_t base) {
    auto &f = cur.linearfresh;
    if (f.size() <= base) return;
    auto n = f[base];
    f.resize(base);
    if (!reachable) return;
    Error(n, cat("this ", TypeStr(n->exprtype ? n->exprtype : ast.voidtype), " is dropped: a "
                 "linear value must be bound with let, passed to a linear parameter, stored in a "
                 "linear field or returned, and whatever takes it consumes it"));
}

// An exit leaves the variables from vars[base] on: each that carries an
// obligation must hold nothing there, or be claimed by a defer the exit
// runs. `ending`: the trusted fn whose own exit this is, where the claim of
// a linear parameter of its ends, provided what it points at holds nothing.
inline void TypeCheck::RequireLinearConsumed(int base, const Node *at, const string &exit,
                                             FnSpec *ending) {
    if (!linearused || !reachable) return;
    for (auto i = (int)vars.size() - 1; i >= base; i--) {
        auto v = vars[i];
        if (!v->linear || !v->assigned) continue;
        auto &o = v->lin;
        if (o.state == LS_CONSUMED || o.state == LS_CLAIMED || o.state == LS_EMPTY) continue;
        auto loc = at ? LocOf(at) : LocOf(v->line);
        auto fail = [&](const string &msg) { ErrorIn(loc, msg, Chain(ActiveExpansionTrace())); };
        if (o.state == LS_MIXED)
            fail(cat(v->name, " is consumed on some paths to ", exit, " and still held on "
                     "others", LinearWhere(o.at), ": every path must consume it"));
        auto mask = LinearLeafMask(v->type);
        // A struct whose linear fields were all taken holds nothing.
        if (!v->type->lq && mask && o.empty == mask) continue;
        if (ending && v->isparam && v->type->lq && v->ownerspec == ending) {
            // A run's elements have no text each: nothing here could say
            // that each was emptied.
            if (v->type->kind == TY_SLICE && HoldsLinear(v->type->sub))
                fail(cat("trusted fn ", ending->sf->name, " ends the claim of ", v->name,
                         " on a run of ", TypeStr(v->type->sub), ", whose elements hold linear "
                         "values: a run of such elements is not supported; keep them in a "
                         "slot_pool, one handle each"));
            if (!mask || o.empty == mask) continue;
            vector<LinearLeaf> leaves;
            LinearLeaves(LinearPointee(v->type), {}, leaves);
            string missing;
            auto nmissing = 0;
            for (size_t k = 0; k < leaves.size(); k++)
                if (!(o.empty & (1u << k))) {
                    Append(missing, missing.empty() ? "" : ", ", leaves[k].path.substr(1));
                    nmissing++;
                }
            fail(cat("trusted fn ", ending->sf->name, " ends the claim of ", v->name, " on a ",
                     TypeStr(LinearPointee(v->type)), " whose linear field",
                     nmissing > 1 ? "s " : " ", missing,
                     " may still hold a value: take() each one before ", exit,
                     ", in the block the caller passes"));
        }
        string how;
        if (!v->type->lq && mask) {
            how = cat("take() each linear field of it, or pass ", v->name, " on whole");
        } else {
            how = cat("release it, return it, store it, or claim it with a defer that does");
        }
        fail(cat(v->name, " (", TypeStr(v->type), ") is still held at ", exit, ": ", how));
    }
}

// A scope's text ended: its variables die there, and the defers written in
// it have run, so what they claimed is consumed from here on.
inline void TypeCheck::LinearScopeEnd(const Scope &s, int scopeidx) {
    if (!linearused || !reachable) return;
    auto &fr = frames.back();
    auto fnend = s.kind == SK_FN && !fr.isfunval && scopeidx == fr.scopebase;
    RequireLinearConsumed(s.varbase, nullptr,
                          fnend ? "the end of the function" : "the end of its block",
                          fnend && fr.sf && fr.sf->trusted ? fr.spec : nullptr);
    if (s.linearclaims)
        for (auto v : vars)
            if (v->linear && v->lin.state == LS_CLAIMED && v->lin.claim == s.serial) {
                v->lin.state = LS_CONSUMED;
                v->lin.claim = 0;
            }
}

// A jump leaves the scopes from `fromscope` on: their defers run, so what
// they claimed is consumed in the flow the jump carries.
inline void TypeCheck::RunLinearClaims(int fromscope) {
    if (!linearused) return;
    for (auto i = fromscope; i < (int)scopes.size(); i++) {
        if (!scopes[i].linearclaims) continue;
        for (auto v : vars)
            if (v->linear && v->lin.state == LS_CLAIMED && v->lin.claim == scopes[i].serial) {
                v->lin.state = LS_CONSUMED;
                v->lin.claim = 0;
            }
    }
}

// The paths joining after `construct` at `at` must agree on every linear
// variable (Austral's rule): one consumed on some and held on others would
// have no state the code after it could rely on.
inline void TypeCheck::LinearAgree(Node *at, const char *construct) {
    if (!linearused || !reachable) return;
    for (auto v : vars) {
        if (!v->linear || v->lin.state != LS_MIXED || v->lin.claim < 0) continue;
        Error(at, cat(v->name, " is consumed on one path through this ", construct,
                      LinearWhere(v->lin.at), " and still held on another: every path must "
                      "consume it, or none"));
    }
}

inline void TypeCheck::ClearLinearEmpties(Node *at) {
    for (auto v : vars) {
        if (!v->linear && !v->linearborrow) continue;
        v->lin.empty = 0;
        // A struct emptied whole by take() can acquire a value again
        // through a field, including through a borrow in a callee.
        if (reachable && v->lin.state == LS_EMPTY && v->type->kind == TY_STRUCT) {
            v->lin.state = LS_HELD;
            v->lin.at = at;
        }
    }
}

// Code here, or a callee, may store a linear value into storage: nothing the
// checker took for empty is known to be any more, and the body's callers
// learn the same (FnSpec::fillslinear).
inline void TypeCheck::NoteLinearFill(Node *at) {
    if (auto spec = CurRealFrame().spec) spec->fillslinear = true;
    ClearLinearEmpties(at);
}

inline TypeCheck::LinearSnapshot TypeCheck::SaveLinear() {
    LinearSnapshot o;
    if (!linearused) return o;
    for (auto v : vars) if (v->linear || v->linearborrow) o.vars.push_back({ v, v->lin });
    o.fresh = cur.linearfresh.size();
    return o;
}

inline void TypeCheck::RestoreLinear(const LinearSnapshot &o) {
    if (!linearused) return;
    for (auto &[v, f] : o.vars) v->lin = f;
    if (cur.linearfresh.size() > o.fresh) cur.linearfresh.resize(o.fresh);
}

// The linear fields a path names, as bits of the variable that answers for
// them: `c.buf` of a struct variable c, `h.buf` of a linear handle h, the
// same through a borrow bound to what h points at (VarDef::linearalias), or
// through any other plain reference, which answers for what the code has
// seen emptied through it (VarDef::linearborrow). The path crosses no other
// reference and no element, whose storage no variable answers for. `whole`:
// the path is the variable itself.
inline bool TypeCheck::LinearPath(Node *n, VarDef *&base, uint32_t &bits, bool &whole) {
    vector<string_view> names;
    while (auto d = Is<Dot>(n)) {
        names.push_back(d->name);
        n = d->obj;
    }
    auto id = Is<Ident>(n);
    if (!id || !id->vdef) return false;
    auto vd = id->vdef;
    if (vd->linearalias) vd = vd->linearalias;
    if (!vd->linear && !vd->linearborrow) return false;
    // A defer's body runs at the exits: what it empties through a borrow
    // says nothing of the code after the defer.
    if (!vd->linear && deferbodies && Depth(vd) <= DeferDepth()) return false;
    base = vd;
    whole = names.empty();
    bits = 0;
    auto st = LinearPointee(vd->type);
    if (whole) {
        bits = LinearLeafMask(vd->type);
        return true;
    }
    if (!st) return false;
    string path;
    for (auto i = names.size(); i-- > 0;) Append(path, ".", names[i]);
    vector<LinearLeaf> leaves;
    LinearLeaves(st, {}, leaves);
    for (size_t k = 0; k < leaves.size() && k < MAXLINEARLEAVES; k++) {
        auto &lp = leaves[k].path;
        // The field itself, or a struct of them.
        if (lp == path || (lp.size() > path.size() && lp.compare(0, path.size(), path) == 0 &&
                           lp[path.size()] == '.'))
            bits |= 1u << k;
    }
    return bits != 0;
}

// An assignment writes over storage holding a linear value, which would drop
// what is there: a variable that holds nothing takes a new value, a trusted
// fn vouches for the slot it reuses, and anything else is a replace().
inline bool TypeCheck::LinearAssign(Node *at, const LVal &lv, TypeExpr *target) {
    if (!HoldsLinear(target)) return false;
    linearused = true;
    if (lv.var && lv.var->linear) {
        NoteDeferLinear(lv.var);
        auto &o = lv.var->lin;
        auto mask = LinearLeafMask(lv.var->type);
        auto holds = lv.var->assigned && reachable &&
                     (o.state == LS_HELD || o.state == LS_CLAIMED || o.state == LS_MIXED) &&
                     !(!lv.var->type->lq && mask && o.state == LS_HELD && o.empty == mask);
        if (holds && !InTrusted())
            Error(at, cat(lv.var->name, " still holds its ", TypeStr(lv.var->type),
                          o.state == LS_CLAIMED ? ", which a defer releases when its block ends"
                                                : "",
                          ": an assignment would drop it; consume it first, or exchange it with "
                          "replace(", lv.var->name, ", ...)"));
        if (holds) NoteLinearFill(at);
        return true;
    }
    // A field its variable has seen emptied, with nothing since that could
    // have filled it, takes a value as an empty variable does:
    // `c.buf = pool.resize(take(c.buf), n)`.
    VarDef *base = nullptr;
    uint32_t bits = 0;
    auto whole = false;
    auto as = Is<Assign>(at);
    auto emptied = as && LinearPath(as->lval, base, bits, whole) && bits &&
                   (base->lin.empty & bits) == bits;
    if (!emptied && !InTrusted()) {
        auto what = ExprStr(as ? as->lval : at);
        Error(at, cat("assigning to ", what, " would drop the ", TypeStr(target), " it holds: "
                      "take() it first, or exchange it with replace(", what, ", ...), which "
                      "returns the old value to consume"));
    }
    // What else the variable has seen emptied stays so: the store went
    // through it, to these fields.
    auto keep = emptied ? base->lin.empty & ~bits : 0;
    NoteLinearFill(at);
    if (emptied) base->lin.empty = keep;
    return true;
}

// A call whose callee may leave by a `return ... from` or a block's return
// (FnSpec::needs) exits every function on the way to its target: none may
// hold an unclaimed linear value across it. Each caller also runs its
// own deferred bodies on that exit, even when the callee was reused.
inline void TypeCheck::CallMayPropagate(Node *at, FnSpec *spec, string_view name) {
    if (!reachable || !spec || spec->needs.empty()) return;
    if (!deferbodies || !InDeferBody()) DeferShrinksLeaving(at, frames.back().scopebase);
    if (!linearused) return;
    auto base = (int)vars.size();
    for (auto t : spec->needs)
        for (auto i = (int)frames.size() - 1; i >= 1; i--)
            if (!frames[i].isfunval && frames[i].spec == t) {
                base = min(base, frames[i].varbase);
                break;
            }
    // The frame making the call is left too, whatever the target.
    base = min(base, frames[RealFrameIndex()].varbase);
    RequireLinearConsumed(base, at,
                          cat("this call of ", name, ", which may return past here (a `return ... "
                              "from`, or a block's return)"),
                          nullptr);
}

// take(place): the linear value a place holds, leaving the place empty (§4.6
// of the design note): an optional reference's null, a slice's empty run,
// each linear field of a struct.
inline Val TypeCheck::CheckTake(Call *c, vector<Node *> &args) {
    linearused = true;
    auto lv = CheckLValue(args[0]);
    // It writes the place: one a marked loop's iteration owns (§11.3).
    ParCapturedWrite(c, args[0], lv, T_ASSIGN, nullptr);
    NoteWrite(lv.var && IsPlainRef(lv.var->type) ? RefProvOf(lv.var).AsRoots() : lv.AsRoots(),
              lv.basevar);
    // Emptied or refilled where a defer body runs (RunDeferKills).
    if (lv.var && IsOptional(lv.var->type)) NoteDeferUnnarrow(lv.var);
    auto t = lv.var ? lv.var->type : lv.type;
    // A plain reference names the place it points at.
    if (IsPlainRef(t) && !t->lq) {
        DerefLValue(lv, args[0]);
        t = lv.type;
    }
    if (!HoldsLinear(t))
        Error(c, cat("take moves a linear value out of the place holding it, and ",
                     ExprStr(args[0]), " is a ", TypeStr(t), ", which holds none"));
    if (!LinearTracked(t))
        Error(c, cat("take moves one linear value, and ", ExprStr(args[0]), " is a ", TypeStr(t),
                     ": its elements leave one at a time, by pop"));
    if (!LinearEmptyable(t))
        Error(c, cat("take leaves its place empty, and a ", TypeStr(t), " has no empty value: "
                     "only an optional reference (linear T?), a slice (linear T[:]) and a "
                     "struct of those do",
                     lv.var && lv.var->linear ? cat("; ", lv.var->name, " is a variable, which "
                                                    "moves by being passed on") : string()));
    VarDef *base = nullptr;
    uint32_t bits = 0;
    auto whole = false;
    auto tracked = LinearPath(args[0], base, bits, whole);
    if (tracked && whole && base == lv.var && base->linear) {
        // The variable's linear value: left empty, which it then reads as.
        UseLinear(base, args[0]);
        NoteDeferLinear(base);
        if (base->lin.state == LS_CLAIMED)
            Error(c, cat(base->name, " is released by the defer", LinearWhere(base->lin.at),
                         ": taking it as well would release it twice"));
        base->lin.state = LS_EMPTY;
        base->lin.at = args[0];
        base->lin.empty = LinearLeafMask(base->type);
    } else {
        if (tracked && deferbodies && Depth(base) <= DeferDepth())
            Error(c, cat("a defer claims a whole linear variable, not a field of one: take ",
                         ExprStr(args[0]), " into a variable of its own, and release that"));
        if (!lv.writable)
            Error(c, cat("cannot take ", ExprStr(args[0]), " through a non-writable value (const, "
                         "or a read-only instantiation, §9.5): take writes the empty value back"));
        if (tracked) base->lin.empty |= bits;
    }
    if (lv.var && IsOptional(lv.var->type)) {
        lv.var->narrowed = nullptr;
        if (auto spec = CurRealFrame().spec; spec && lv.var->ownerspec != spec)
            spec->record.reboundoptionals.insert(lv.var);
    }
    args[0]->exprtype = t;
    // A relative link gives the reference it stands for.
    auto vt = IsRelRef(t) ? LoadType(t) : t;
    c->rettypes.push_back(vt);
    Val v;
    v.type = vt;
    if (IsRefOrSlice(t)) {
        // The value points where the place's did.
        auto rv = ContainerRead(lv);
        if (lv.var && IsRefOrSlice(lv.var->type)) rv.SetProv(RefProvOf(lv.var));
        v.SetProv(rv);
    } else {
        v.Set(TempRoot(), false);
        if (HoldsPlainRef(t)) {
            auto rv = lv.var ? Val {} : ContainerRead(lv);
            v.contents = lv.var ? lv.var->contents : rv.contents;
            v.holderset = true;
        }
    }
    return v;
}

// replace(place, v): stores v in a place holding a linear value and gives
// back what was there, for the caller to consume.
inline Val TypeCheck::CheckReplace(Call *c, vector<Node *> &args) {
    linearused = true;
    auto lv = CheckLValue(args[0]);
    // It writes the place: one a marked loop's iteration owns (§11.3).
    ParCapturedWrite(c, args[0], lv, T_ASSIGN, nullptr);
    NoteWrite(lv.var && IsPlainRef(lv.var->type) ? RefProvOf(lv.var).AsRoots() : lv.AsRoots(),
              lv.basevar);
    // Emptied or refilled where a defer body runs (RunDeferKills).
    if (lv.var && IsOptional(lv.var->type)) NoteDeferUnnarrow(lv.var);
    auto t = lv.var ? lv.var->type : lv.type;
    auto throughref = IsPlainRef(t) && !t->lq;
    if (throughref) {
        DerefLValue(lv, args[0]);
        t = lv.type;
    }
    if (!HoldsLinear(t))
        Error(c, cat("replace exchanges the linear value a place holds, and ", ExprStr(args[0]),
                     " is a ", TypeStr(t), ", which holds none: assign it"));
    if (!LinearTracked(t))
        Error(c, cat("replace exchanges one linear value, and ", ExprStr(args[0]), " is a ",
                     TypeStr(t), ": its elements enter and leave one at a time, by push and pop"));
    VarDef *base = nullptr;
    uint32_t bits = 0;
    auto whole = false;
    auto tracked = LinearPath(args[0], base, bits, whole);
    auto wholevar = tracked && whole && base == lv.var && base->linear;
    if (wholevar) {
        UseLinear(base, args[0]);
        NoteDeferLinear(base);
        if (base->lin.state == LS_CLAIMED)
            Error(c, cat(base->name, " is released by the defer", LinearWhere(base->lin.at),
                         ": the value replace returns would be released as well"));
    } else if (!lv.writable && !(lv.var && lv.var->linear)) {
        Error(c, cat("cannot replace ", ExprStr(args[0]), " through a non-writable value "
                     "(const, or a read-only instantiation, §9.5)"));
    }
    args[0]->exprtype = t;
    RecordLocation(args[0], lv, throughref, c->line);
    auto vt = IsRelRef(t) ? LoadType(t) : t;
    Val old;
    old.type = vt;
    if (IsRefOrSlice(t)) {
        auto rv = ContainerRead(lv);
        if (lv.var && IsRefOrSlice(lv.var->type)) rv.SetProv(RefProvOf(lv.var));
        old.SetProv(rv);
    } else {
        old.Set(TempRoot(), false);
        if (HoldsPlainRef(t)) {
            auto rv = lv.var ? Val {} : ContainerRead(lv);
            old.contents = lv.var ? lv.var->contents : rv.contents;
            old.holderset = true;
        }
    }
    Val nv;
    {
        // The new value is stored where the old one lay.
        DestScope ds(*this, Dest(lv, lv.var && IsRefOrSlice(t), lv.reached));
        SlotScope ss(*this, true);
        nv = CheckValue(args[1], t);
    }
    // A variable now points where either value did.
    if (lv.var && IsRefOrSlice(t) && !lv.var->isglobal) AddBinding(lv.var, nv);
    if (lv.var && IsOptional(lv.var->type)) {
        lv.var->narrowed = nullptr;
        if (auto spec = CurRealFrame().spec; spec && lv.var->ownerspec != spec)
            spec->record.reboundoptionals.insert(lv.var);
    }
    if (wholevar) {
        if (reachable) {
            if (base->lin.state == LS_CONSUMED || base->lin.state == LS_MIXED)
                Error(c, cat("cannot consume ", base->name, " while computing its replacement in "
                             "replace(): replace() also returns its previous value"));
            if (base->lin.state == LS_CLAIMED)
                Error(c, cat(base->name, " is released by the defer", LinearWhere(base->lin.at),
                             ": the value replace returns would be released as well"));
            base->lin = LinearFlow {};
        }
        NoteLinearFill(c);
        if (reachable && LinearEmptyable(base->type) && HoldsNothing(args[1])) {
            base->lin.state = LS_EMPTY;
            base->lin.at = c;
            base->lin.empty = LinearLeafMask(base->type);
        }
    } else {
        if (reachable && tracked && base->linear &&
            (base->lin.state == LS_CONSUMED || base->lin.state == LS_MIXED))
            Error(c, cat("cannot consume ", base->name, " while replacing ", ExprStr(args[0]),
                         ": the new value would be written into a consumed variable"));
        auto keep = tracked ? base->lin.empty & ~bits : 0;
        NoteLinearFill(c);
        if (tracked) base->lin.empty = keep;
    }
    c->rettypes.push_back(vt);
    return old;
}

}  // namespace goose
