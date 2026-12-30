// Goose compiler — the typechecker's expressions (definitions of TypeCheck
// members, typecheck.h): lvalue paths, values with reference transparency
// (§3.8) and the implicit conversions (§6.3, §3.10), the store rule (§9.2),
// constant folding and operand unification (§6.1), and struct and variant
// literals (§4.2).
#pragma once

namespace goose {

// ------------------------------------------------------------------
// Lvalue paths: names, fields, elements, optionally through references.

inline TypeCheck::LVal TypeCheck::CheckLValue(Node *n, const Assign *assign) {
    DestScope ds(*this, Dest {});
    NodeScope ns(*this, n);
    // The value the path denotes, recorded as its Check would (Ident::Check,
    // ContainerRead): what the operands evaluated before a later point of
    // the statement hold (HeldOperands).
    auto record = [&](const LVal &lv) {
        Val v;
        v.type = LoadType(lv.type);
        v.SetProv(lv);
        RecordVal(n, v);
    };
    auto stored = assign && (assign->op == T_ASSIGN || assign->op == T_DOTASSIGN);
    auto start = stored ? PathStart(n) : FilledRoot(n);
    Saved<Ident *> filled(cur.filledroot, start ? start : cur.filledroot);
    if (auto id = Is<Ident>(n)) {
        if (!id->expansionerror.empty()) Error(id, string(id->expansionerror));
        auto vd = LookupVar(id->name, id->ns, n);
        if (!vd) {
            if (auto kind = ScopeNameKind(id->name))
                Error(n, cat(id->name, " names a ", kind, ", not a variable"));
            Error(n, cat("unknown variable: ", id->name));
        }
        // A local's first assignment may construct it, but a global is
        // constructed only by its own initializer (§11.1): before that has
        // run, no path may start at it, whether it reads or writes.
        if (vd->isglobal) RequireAssigned(vd, n);
        if (!assign || assign->op != T_ASSIGN) RequireComplete(vd->type, n->line);
        if (deferbodies) NoteDeferMention(vd);
        id->vdef = vd;
        id->linearmove = false;
        // Only a whole assignment may give a consumed variable a new value.
        // A compound update and a write through a reference read its old one.
        if (vd->linear && vd->assigned) {
            auto whole = assign && (assign->op == T_DOTASSIGN ||
                                    (assign->op == T_ASSIGN && vd->type->kind != TY_REF));
            if (!whole) UseLinear(vd, n);
        }
        LVal lv;
        // An optional index's storage takes null whatever a test showed.
        lv.type = vd->narrowed && !IsIndexOpt(vd->type) ? vd->narrowed : vd->type;
        lv.var = vd;
        lv.Set(vd, true);
        lv.byteview = ByteViewIn(vd);
        // Contents are writable unless the type says const or the binding
        // is a copy (§9.5). Whether the variable itself is assigned is up
        // to its binding alone (`let`, a copy: WholeWritable, §4.4).
        lv.writable = !vd->copybind && !vd->parindex && !(vd->type && vd->type->cq);
        lv.letbound = !vd->isvar;
        lv.letname = vd->name;
        lv.copyof = vd->copybind ? vd : nullptr;
        lv.reusable = vd->reusable;
        lv.basevar = vd;
        NoteOuterRead(vd);
        ParCaptureLV(vd, lv, n);
        n->exprtype = vd->type;
        if (IsRefOrSlice(lv.type)) {
            Val v;
            v.type = LoadType(lv.type);
            v.SetProv(RefProvOf(vd));
            RecordVal(n, v);
        } else {
            record(lv);
        }
        return lv;
    }
    if (auto d = Is<Dot>(n)) {
        if (d->incomplete) IncompleteDot(d);
        auto lv = LValueBase(d->obj);
        auto base = lv.type;
        DerefLValue(lv, d->obj);
        ReapplyParCapture(lv, base->kind == TY_REF);
        CheckAccessorOwner(d, d->accessorowner, lv.type);
        auto rootfield = lv.type->kind == TY_STRUCT && GetStructInst(lv.type)->st->isroot;
        ResolveMemberLValue(lv, d);
        if (rootfield) ParUseRoots(lv);
        if (lv.intemp) NoRelRefTempRead(d->obj, base, lv.type);
        n->exprtype = lv.type;
        RecordVal(n, ContainerRead(lv));
        return lv;
    }
    if (auto ix = Is<Index>(n)) {
        auto lv = LValueBase(ix->obj);
        auto crossed = lv.type->kind == TY_REF;
        DerefLValue(lv, ix->obj);
        crossed = crossed || lv.type->kind == TY_SLICE;
        SliceProvenance(lv, ix->obj);
        ReapplyParCapture(lv, crossed);
        TypeExpr *elem;
        if (lv.type->kind == TY_SLICE) {
            elem = lv.type->sub;
        } else {
            if (lv.type->kind != TY_ARRAY)
                Error(n, cat("cannot index a value of type ", TypeStr(lv.type)));
            elem = lv.type->arr->sub;
        }
        if (ClassOf(elem) != SC_FIXED)
            Error(n, cat(lv.type->kind == TY_SLICE ? "slices" : "arrays",
                         " of variable-size elements cannot be indexed, only iterated; for "
                         "random access, keep your own array of references to them (§3.3)"));
        if (lv.intemp) NoRelRefTempRead(ix->obj, lv.type, elem);
        CheckIntAny(ix->idx);
        if (lv.type->cq) lv.writable = lv.parwritable = false;   // An element of a const value.
        // Inside a par for body, the element at the iteration's index of a
        // captured array is the iteration's own, writable as the array is
        // outside the body (§11.3); the path on from it is ordinary until it
        // crosses a reference or slice stored there (ReadBackLVal).
        // At the index of a loop around the innermost, the element is an
        // iteration of that loop's own: to the loops inside it, storage
        // they capture still, a part of which a later step of the path may
        // hand to an iteration of theirs.
        size_t k = 0;
        if (auto owner = lv.parcapt ? ParIndexOwner(lv.parcapt, ix->idx, k) : nullptr) {
            auto o = ParOwned(*owner, lv.parcapt, ix->obj, lv,
                              lv.type->kind == TY_SLICE || lv.throughload, ix);
            o->outer = lv.parouter;
            // The mention that is owned is the path's variable; below the
            // element of an outer loop's iteration it lies under that step.
            auto base = ix->obj;
            while (lv.parouter && !lv.parplain) {
                if (auto d = Is<Dot>(base)) base = d->obj;
                else if (auto bi = Is<Index>(base)) base = bi->obj;
                else break;
            }
            ParOwnedUseIn(*owner, lv.parcapt, base);
            if (owner == CurParBody()) {
                lv.writable = lv.parwritable && !lv.type->cq;
                lv.parcapt = nullptr;
            } else if (k < 32) {
                lv.parouter |= 1u << k;
            }
        } else if (lv.parcapt) {
            // At the index of a marked loop around the innermost, of an array
            // that loop's body declares: one element for every iteration of
            // the loops inside, as its own element at that index is.
            auto outer = false;
            auto frame = RealFrameIndex();
            for (auto j = parbodies.size(); j-- > 0 && parbodies[j].frame == frame && !outer;)
                if (IsParIndexOf(parbodies[j], ix->idx)) {
                    outer = true;
                    if (j < 32) lv.parouter |= 1u << j;
                }
            if (!outer) lv.parplain = true;
        }
        lv.paruse = nullptr;
        lv.letbound = false;
        lv.type = elem;
        lv.var = nullptr;
        lv.fromstorage = true;
        lv.isslot = true;
        lv.isvarint = elem->kind == TY_INT && elem->intstorage == IS_VARINT;
        n->exprtype = lv.type;
        RecordVal(n, ContainerRead(lv));
        return lv;
    }
    Error(n, "not an assignable location");
}

// The base of a path: itself a path, or any other expression (a call
// result, a string literal, ...) whose value is then addressed. A null
// root means static data; a temporary has a root of its own (TempRoot).
// `cmpview`: the path is the slice `==` compares an operand as (§4.5),
// which ends with the comparison, so it may view a temporary array literal.
// Whether an uninitialized fixed `var` local of type t has a valid value in
// every byte (plain numbers and fixed structs/arrays of them), so that it may
// be filled in place (typecheck_fill.h): no part of it is a reference, slice,
// enum tag, boolean, index bound or limited-array length to be read before
// it is written.
inline bool TypeCheck::SafeUninitAccess(TypeExpr *t) {
    switch (t->kind) {
        case TY_INT: return !t->ix && t->intstorage != IS_VARINT;
        case TY_FLT: return true;
        case TY_ARRAY: return t->arr->akind == A_FIXED && SafeUninitAccess(t->arr->sub);
        case TY_STRUCT: return !AnyField(t, [&](TypeExpr *ft) { return !SafeUninitAccess(ft); });
        default: return false;
    }
}

inline TypeCheck::LVal TypeCheck::LValueBase(Node *n, bool cmpview) {
    DestScope ds(*this, Dest {});
    if (Is<Ident>(n) || Is<Dot>(n) || Is<Index>(n)) {
        auto lv = CheckLValue(n);
        if (lv.var) RequireAssigned(lv.var, n);
        return lv;
    }
    auto v = CheckV(n, nullptr);
    NoUntypedEmptyArray(v, n, "an index, slice or field of it");
    if (!cmpview) NoTemporaryLiteral(n, v.type);
    n->exprtype = v.type;
    LVal lv;
    lv.type = v.type;
    lv.SetProv(v);
    // A value result is materialized in its own temporary storage. References
    // and slices instead retain the (possibly inexact) owner they borrow.
    lv.intemp = TempContents(v, lv.contents);
    if (lv.intemp) lv.Set(v.Root(), true);
    return lv;
}

// An array literal of variable-size elements is a T[] (§3.3), and such a
// value comes into existence only where a construction context builds it
// (§4.2). A statement temporary would have to hold it for a slice or
// reference to view, where a fixed one is a plain C temporary.
inline void TypeCheck::NoTemporaryLiteral(Node *n, TypeExpr *t) {
    if (!Is<ArrayLit>(n) || ClassOf(t) == SC_FIXED) return;
    Error(n, cat("an array literal of variable-size elements is a ", TypeStr(t),
                 ", built only in a construction context (§4.2), never as a temporary "
                 "for a slice or reference to view; bind it to a variable first"));
}

inline void TypeCheck::OptionalDerefError(Node *receiver, Node *at) {
    if (Is<Dot>(receiver) || Is<Index>(receiver))
        Error(at, cat("only variables can be narrowed: bind `", ExprStr(receiver),
                      "` to a local with `.=` and test the local before use"));
    Error(at, "optional value must be narrowed (if/guard/assert) before use");
}

// Crossing a reference in a path (auto-deref, §3.8): the storage owner
// becomes the reference's root, writability its provenance, and the rest of
// the path lies in its pointee (Prov::reached).
inline void TypeCheck::DerefLValue(LVal &lv, Node *at) {
    if (lv.type->kind != TY_REF) return;
    if (lv.type->ref->optional) OptionalDerefError(at, at);
    // Reading a reference variable requires it to have a value.
    if (lv.var) {
        RequireAssigned(lv.var, at);
        lv.SetProv(RefProvOf(lv.var));
    } else if (lv.fromstorage) {
        // Crossing a reference the path read out of a container: it is a
        // read-back, so where it points is re-derived, and it is as writable
        // as its slot says rather than the path to the slot (§9.5). A
        // relative one loads as an ordinary reference into the same pool,
        // so it keeps the container's root.
        ReadBackLVal(lv, at);
    }
    lv.type = lv.type->ref->sub;
    lv.reached = LoadType(lv.type);
    lv.var = nullptr;
    lv.letbound = false;
    lv.throughref = true;
    // The pointee may be a whole grow-shrink array, or a variable holding a
    // view into one (RootAlt::slotread), and is none of the views a class's
    // storage holds (RootAlt::classread).
    lv.isslot = false;
    lv.ClearReads();
    if (lv.type->kind == TY_INT && lv.type->intstorage == IS_VARINT) lv.isvarint = true;
}

// A global is unassigned until the driver reaches its declaration, which
// is when its initializer runs (§11.1). `use`: what reads vd where no
// identifier at `at` names it.
inline void TypeCheck::RequireAssigned(VarDef *vd, Node *at, string_view use) {
    if (vd->assigned) return;
    auto inplace = !vd->isglobal && vd->isvar && FilledInPlace(vd->type);
    if (inplace && at == cur.filledroot) return;
    // Its initializer's check failed and reported why: a use is no error
    // of its own.
    if (failedglobals.count(vd)) throw Abandoned {};
    // A frame's layout check runs at no time of the program's (LayoutRoot),
    // and may come before a global's initializer has given it a type.
    if (layoutdepth && vd->isglobal)
        Error(at, cat("the frame of a coro fn is laid out where its type is first needed, "
                      "which is before the declaration of ", vd->name, " (", Where(vd->line),
                      ") has given it a type: write the type in that declaration, or move it "
                      "ahead of what needs the frame (§7.16)"));
    auto order = vd->isglobal
                     ? cat(": globals initialize in declaration order, imported files first "
                           "(§11.1), so ", vd->name, " has no value until its initializer at ",
                           Where(vd->line), " has run")
                     : string();
    if (!use.empty()) Error(at, cat(use, " reads ", vd->name, " before it is assigned", order));
    if (inplace) NotFilled(vd, at);
    Error(at, cat("variable ", vd->name, " may be used before it is assigned", order));
}

// A conversion into an index or bound type, and from_bytes' verification of
// one, compare against its array's length (§3.11): a read of the global
// holding the array, which the type names rather than the code.
inline void TypeCheck::RequireIndexArray(TypeExpr *t, Node *at, string_view what) {
    auto a = t->ix->arr;
    RequireAssigned(a->componentowner ? a->componentowner : a, at,
                    cat(what, " checks against ", a->name, ".len, which"));
}

// Accessing through a slice variable: writes and roots follow the slice
// value's provenance, not the variable's own var-ness. What is indexed or
// sliced lies in the elements it views (Prov::reached).
inline void TypeCheck::SliceProvenance(LVal &lv, Node *at) {
    if (lv.type->kind != TY_SLICE) return;
    if (!lv.var) {
        if (lv.fromstorage) {
            ReadBackLVal(lv, at);
        } else if (lv.throughref) {
            Roots slot = lv;
            lv.SetProv(SlotView(lv, lv.type));
            ParSlotLoaded(slot, lv, at);
        }
        lv.reached = lv.type->sub;
        return;
    }
    RequireAssigned(lv.var, at);
    lv.SetProv(RefProvOf(lv.var));
    lv.reached = lv.type->sub;
    lv.var = nullptr;
}

// A location whose own type is a reference or slice: the value loaded out
// of it is a read-back, so its root is re-derived (§9.5). Out of a field or
// an element it is as writable as the slot says (SlotLoadWritable); a slice
// loaded through a reference is no more writable than the reference.
inline void TypeCheck::ReadBackLVal(LVal &lv, Node *at) {
    if (!IsRefOrSlice(lv.type)) return;
    for (auto &a : lv.alts)
        if (a.exact && a.root) JoinOpenStores(a.root->heldholder ? a.root->heldholder : a.root);
    // A byte view can point at any typed storage. Its owner cannot be
    // recovered by enumerating u8 containers. Global slots may have been
    // filled by functions whose stores have not yet been checked. That
    // matters to a grow-only array's shrink (§5.1), whose byte views are
    // stored like any other view; a grow-shrink array's shrink passes over
    // a slot read, byte view or not (§5.2).
    lv.byteview = LoadsByteView(lv, lv.type);
    // What was stored into a slot passed the store rule (§5.2) with its own
    // provenance; the container's says nothing about it.
    auto slotread = lv.isslot && SlotReadable(lv.type);
    auto rb = ReadBackRoot(lv.type, lv, lv.byteview, lv.intemp ? &lv.contents : nullptr,
                           slotread, true);
    lv.TakeAlts(rb);
    for (auto &a : lv.alts) a.slotread = slotread;
    lv.freshview = false;
    lv.reached = nullptr;
    lv.intemp = false;
    lv.writable = lv.isslot ? SlotLoadWritable(lv.type, lv.writable)
                            : lv.writable && !lv.type->cq;
    lv.throughload = true;
    NoteLoaded(lv, at);
}

// How writable a reference or slice loaded out of a field or an element of
// type t is, the path to the slot being as writable as `path` (§9.5): as the
// slot's type says, whatever the path, since a read-only one is stored only
// in a `const` slot, and `const` is shallow. But a self-relative reference
// points within the value or array its slot lies in (§3.9), which is no more
// writable through it than along the path.
inline bool TypeCheck::SlotLoadWritable(TypeExpr *t, bool path) {
    auto selfrel = IsSelfRelRef(t);
    return !t->cq && (path || !selfrel);
}

// The value a field or element location yields: the load, which for a
// reference or slice is a read-back (ReadBackLVal).
inline Val TypeCheck::ContainerRead(LVal lv, Node *at) {
    Val v;
    if (lv.type->kind == TY_SLICE) {
        v.slot = lv;
        v.hasslot = true;
    }
    ReadBackLVal(lv, at);
    v.type = LoadType(lv.type);
    v.SetProv(lv);
    if (!IsRefOrSlice(v.type) && HoldsPlainRef(v.type)) {
        v.byteview = LoadsByteView(lv, v.type);
        // What a holder read out of a container points at is bounded by
        // the container: everything stored into it had to outlive it, and
        // where that is one local holder, its record says where (HeldAt).
        // Out of a temporary, it points where the temporary's contents do.
        // Out of a field or an element, every reference it holds was stored
        // there, so none points into a grow-shrink array (RootAlt::slotread).
        if (lv.intemp) {
            v.contents = lv.contents.roots;
        } else {
            v.contents = HeldAt(lv);
            for (auto &a : v.contents.alts) a.slotread = lv.isslot;
        }
        v.holderset = true;
        v.holderfrom = lv.intemp ? lv.contents.from : HolderSource(lv);
        MarkClassCopy(v);
    }
    // The contents of a slot of a const type are read-only, as a variable's
    // are (§9.5), where its value is bound by reference, taken as a slice or
    // grown; the slot itself is assigned as a whole along its path (§4.4).
    if (!IsRefOrSlice(lv.type) && lv.type->cq) v.writable = false;
    v.lvalue = v.type->kind != TY_REF;
    // A varint is written only at construction (§3.6): a reference to one,
    // which binds as a varint& (StorageType), is read-only, as `&` makes it.
    if (IsVarintT(lv.type)) {
        v.isvarint = true;
        v.writable = false;
    }
    return v;
}

// The operands of n, in evaluation order (§2), each with how n consumes it
// once its later operands have run. A call consumes its receiver and
// arguments at the call; print, str and format render each argument just
// before the next runs (EmitFormatInto, EmitStr), so an earlier argument is
// nothing afterwards, and only the one being rendered is held (HeldOperands).
// A condition and a scrutinee are read before the construct's parts run, so
// they hold nothing over them: a match binder is a variable in scope, which
// the scans see. A `for` walks its sequence in place, so that is held while
// the body runs (HoldForSequence).
template<typename F> void TypeCheck::ForOperands(Node *n, F f) {
    if (auto c = Is<Call>(n)) {
        // A lowered coroutine call runs as its block (CheckLoweredCall),
        // whose StructLit holds the cloned arguments; the original callee
        // and args remain as written for diagnostics.
        if (c->lowered) return;
        auto builtin = c->builtin >= 0;
        auto member = builtin && (BuiltinByKind(c->builtin).flags & BF_MEMBER);
        auto repl = builtin && c->builtin == B_REPLACE;
        auto render = builtin && (c->builtin == B_PRINT || c->builtin == B_STR ||
                                  c->builtin == B_FORMAT);
        auto first = true;
        auto kind = [&]() {
            auto k = first && member ? HK_RECEIVER
                     : first && repl ? HK_LOCATION
                     : render        ? HK_NONE
                                     : HK_VALUE;
            first = false;
            return k;
        };
        if (auto d = Is<Dot>(c->callee)) f(d->obj, kind());
        for (auto a : c->args) f(a, kind());
        return;
    }
    if (auto ix = Is<Index>(n)) {
        f(ix->obj, HK_ELEMS);
        f(ix->idx, HK_VALUE);
        return;
    }
    if (auto se = Is<SliceExpr>(n)) {
        f(se->obj, HK_ELEMS);
        if (se->lo) f(se->lo, HK_VALUE);
        if (se->hi) f(se->hi, HK_VALUE);
        return;
    }
    if (auto b = Is<Binary>(n)) {
        f(b->left, HK_VIEW);
        f(b->right, HK_VALUE);
        return;
    }
    if (auto a = Is<Assign>(n)) {
        f(a->lval, HK_LOCATION);
        f(a->rhs, HK_VALUE);
        return;
    }
    if (auto al = Is<ArrayLit>(n)) {
        for (auto e : al->elems) f(e, HK_VALUE);
        if (al->fillval) f(al->fillval, HK_VALUE);
        if (al->fillcount) f(al->fillcount, HK_VALUE);
        if (al->capexpr) f(al->capexpr, HK_VALUE);
        return;
    }
    if (auto sl = Is<StructLit>(n)) {
        for (auto &fi : sl->inits) f(fi.val, HK_VALUE);
        return;
    }
    if (auto r = Is<Return>(n)) {
        for (auto v : r->vals) f(v, HK_VALUE);
        return;
    }
    if (auto vd = Is<VarDecl>(n)) {
        for (auto i : vd->inits) f(i, HK_VALUE);
        return;
    }
    if (Is<Unary>(n) || Is<AsCast>(n) || Is<Dot>(n) || Is<IncDec>(n) || Is<Break>(n)) {
        n->Children([&](Node *ch) { f(ch, HK_VALUE); });
        return;
    }
    // A range's bounds, like a count, are read once, before the first
    // iteration: they hold nothing.
    if (auto fl = Is<ForLoop>(n)) {
        if (!Is<RangeExpr>(fl->iter)) f(fl->iter, HK_SEQUENCE);
        return;
    }
    // Conditions, scrutinees, blocks and bodies: nothing held.
}

// Where child is among parent's operands, or -1. Operands are mostly entered
// in order, so a list's (an array literal's elements, a call's arguments) is
// tried at `next`, the one after the last entered, first: a scan for each of
// a long literal's elements takes time quadratic in its length.
inline int TypeCheck::OperandIndex(Node *parent, Node *child, int next) {
    auto u = (size_t)next;
    Node *guess = nullptr;
    if (next < 0) {
    } else if (auto al = Is<ArrayLit>(parent)) {
        if (u < al->elems.size()) guess = al->elems[u];
    } else if (auto sl = Is<StructLit>(parent)) {
        if (u < sl->inits.size()) guess = sl->inits[u].val;
    } else if (auto c = Is<Call>(parent); c && !c->lowered) {
        if (Is<Dot>(c->callee)) u--;
        if (u < c->args.size()) guess = c->args[u];
    }
    if (guess && guess == child) return next;
    auto idx = -1, i = 0;
    ForOperands(parent, [&](Node *ch, HoldKind) {
        if (ch == child) idx = i;
        i++;
    });
    return idx;
}

// Enters n, the operand its parent is at, or a node checked on its own (a
// statement, a path the checker walks itself); the same node entered again
// on the way, as a path is by its node's Check, stays one entry.
inline bool TypeCheck::Descend(Node *n) {
    if (!cur.nodepath.empty() && cur.nodepath.back().node == n) return false;
    auto idx = cur.nodepath.empty() ? -1 : OperandIndex(cur.nodepath.back().node, n,
                                                        cur.nodepath.back().pos);
    if (idx >= 0) cur.nodepath.back().pos = idx;
    cur.nodepath.push_back({ n, idx, 0, false, (int)frames.size() - 1 });
    return true;
}

// Leaves the innermost node: as an operand it has been evaluated, so its
// parent stands past it. An error's unwinding leaves a path a body's check
// replaced (CheckSpecBody) as it is.
inline void TypeCheck::Ascend(Node *n) {
    if (cur.nodepath.empty() || cur.nodepath.back().node != n) return;
    auto e = cur.nodepath.back();
    cur.nodepath.pop_back();
    if (e.idx >= 0 && !cur.nodepath.empty()) cur.nodepath.back().pos = e.idx + 1;
}

// What the operand n of `parent`, whose value is v, holds live: its value
// where it is a reference or slice; an array's elements where the parent
// views them (HK_VIEW), or indexes or slices them (HK_ELEMS, the elements the
// path leads to, a temporary's exactly); the references a holder holds,
// each as a reference to its pointee; a builtin's receiver as a reference
// to the array it is, or its elements where the builtin reads them
// (to_bytes, a slice); an assignment's location as recorded (CheckAssign).
template<typename F>
void TypeCheck::HoldAs(Node *n, const Val &v, HoldKind kind, Node *parent, const char *render,
                       F f) {
    if (!v.type || kind == HK_NONE) return;
    auto t = v.type;
    auto hold = [&](Val hv, bool location = false, bool elems = false) {
        f(Held { n, std::move(hv), location, render, elems });
    };
    switch (kind) {
        case HK_LOCATION: {
            Held h { n, v, true, render };
            h.replaced = Is<Call>(parent) != nullptr;
            f(h);
            return;
        }
        case HK_ELEMS: {
            auto d = IsPlainRef(t) ? DecayRef(v) : v;
            TypeExpr *elem = d.type->kind == TY_ARRAY ? d.type->arr->sub
                             : d.type->kind == TY_SLICE ? d.type->sub : nullptr;
            if (!elem) return;
            if (IsTemp(d.Root())) d.Set(d.Root(), true);
            d.type = ast.SliceOf(elem, n->line);
            hold(d, false, true);
            return;
        }
        case HK_RECEIVER: {
            auto c = (Call *)parent;
            auto rt = IsPlainRef(t) ? t->ref->sub : t;
            TypeExpr *elem = rt->kind == TY_ARRAY ? rt->arr->sub
                             : rt->kind == TY_SLICE ? rt->sub : nullptr;
            auto held = v;
            auto elems = c->builtin == B_TO_BYTES || rt->kind == TY_SLICE;
            if (elems) {
                if (!elem) return;
                held.type = ast.SliceOf(elem, n->line);
            } else if (held.type->kind != TY_REF) {
                held.type = ast.RefTo(rt, n->line);
            }
            if (IsTemp(held.Root()) && t->kind != TY_REF && t->kind != TY_SLICE)
                held.Set(held.Root(), true);
            hold(held, false, elems);
            return;
        }
        case HK_SEQUENCE:
            HoldForSequence((ForLoop *)parent, v, f);
            return;
        default: break;
    }
    // HK_VALUE and HK_VIEW: values constructed in argument, literal and
    // result slots own their copies; references, slices and reference fields
    // still retain borrows, and an array operand viewed as a sequence its
    // elements until the operation ends.
    if (IsRefOrSlice(t)) {
        hold(v);
        return;
    }
    if (kind == HK_VIEW && t->kind == TY_ARRAY && ClassOf(t) != SC_FIXED) {
        auto view = v;
        view.type = ast.SliceOf(t->arr->sub, n->line);
        hold(view, false, true);
    }
    if (HoldsPlainRef(t)) {
        vector<TypeExpr *> pointees;
        RefPointees(t, pointees);
        auto held = v;
        held.TakeAlts(ContentsOf(v));
        for (auto pt : pointees) {
            held.type = ast.RefTo(pt, n->line);
            hold(held);
        }
    }
}

// What a `for` over an array or slice, whose sequence has the value v, reads
// on every iteration while its body runs (§6.5). Codegen spells the path to
// the sequence into the loop (ForLoop::CgStmt, GenLoc): each reference or
// slice the path loads out of a field or element is loaded again, from where
// it lies, and the sequence is walked in place, as a view of its elements --
// unless it is a variable, which the loop names and the scans see, or a
// resizable array, whose length the loop reads again and whose elements
// never move. A reference to a slice is held as it is: the slice it refers
// to is read again too (HeldRefsMayPointInto).
template<typename F> void TypeCheck::HoldForSequence(ForLoop *fl, const Val &v, F f) {
    if (fl->iterkind != IK_ARRAY && fl->iterkind != IK_SLICE) return;
    auto hold = [&](Node *n, Val hv, bool reread) {
        // A temporary is storage of its own, which nothing names to shrink.
        for (auto &a : hv.alts)
            if (IsTemp(a.root)) a.exact = true;
        f(Held { .node = n, .v = std::move(hv), .loop = fl, .reread = reread });
    };
    // `&` of a path is that path.
    auto unwrap = [](Node *n) {
        auto u = Is<Unary>(n);
        if (u && u->op == T_BITAND && (Is<Ident>(u->child) || Is<Dot>(u->child) ||
                                       Is<Index>(u->child)) &&
            u->child->exprtype && u->child->exprtype->kind != TY_REF)
            return u->child;
        return n;
    };
    auto path = unwrap(fl->iter);
    if (!Is<Ident>(path)) {
        auto seq = v;
        if (IsPlainRef(seq.type) && seq.type->ref->sub->kind != TY_SLICE) seq = DecayRef(seq);
        auto st = seq.type;
        if (st->kind != TY_ARRAY) {
            hold(fl->iter, seq, false);
        } else if (ClassOf(st) != SC_RESIZABLE) {
            seq.type = ast.SliceOf(st->arr->sub, fl->iter->line);
            hold(fl->iter, seq, false);
        }
    }
    for (auto n = path;;) {
        Node *obj;
        if (auto d = Is<Dot>(n); d && !d->variantconst) obj = d->obj;
        else if (auto ix = Is<Index>(n)) obj = ix->obj;
        else break;
        // The slot lies in what obj is, or leads to.
        auto ov = nodevals.find(obj);
        if (n->exprtype && IsRefOrSlice(n->exprtype) && ov) {
            auto slot = DecayRef(*ov);
            slot.byteview = false;
            slot.type = ast.SliceOf(LoadType(n->exprtype), n->line);
            hold(n, slot, true);
        }
        n = unwrap(obj);
    }
}

// Every value evaluated before the point being checked that is still live:
// the operands each node on the path has evaluated so far (its parent
// consumes them after this point), as their parents hold them. A call at
// the point itself, applying its callee's effects, has consumed its own
// operands: what the callee does to them its parameters' pairs judge
// (§5.1, NoteLiveViews). The exception is the argument print, str or format
// is rendering (`cur.renderarg`): its views, where a struct, enum or array
// argument lies (`cur.renderwhere`), and the parts the rendering is walking
// in place (`cur.renderwalks`), which an overload of a part runs in the
// middle of rendering.
template<typename F> void TypeCheck::HeldOperands(F f) {
    for (auto &e : cur.nodepath) {
        auto own = e.discovering || (&e == &cur.nodepath.back() && Is<Call>(e.node));
        auto i = 0;
        ForOperands(e.node, [&](Node *ch, HoldKind kind) {
            auto at = i++;
            if (at >= e.pos) return;
            auto cv = nodevals.find(ch);
            if (!cv) return;
            if (ch == cur.renderarg && cur.rendering) {
                HoldAs(ch, *cv, HK_VIEW, e.node, cur.rendering, f);
                if (ch == cur.renderwhere) {
                    auto where = *cv;
                    where.type = ast.RefTo(where.type, ch->line);
                    f(Held { ch, std::move(where), false, cur.rendering });
                }
                for (auto &w : cur.renderwalks) {
                    auto walked = w;
                    walked.type = ast.RefTo(w.type, ch->line);
                    f(Held { .node = ch, .v = std::move(walked), .render = cur.rendering,
                             .inplace = true });
                }
                return;
            }
            if (own) return;
            HoldAs(ch, *cv, kind, e.node, nullptr, f);
        });
    }
}

// Every part of the statement that runs after the point being checked: the
// operands each node on the path has not evaluated yet, the one being
// checked excluded, where the point is in the head of a construct, the parts
// the head decides between, and where it is in an argument, the call's
// trailing block. Each comes with the frame it is checked in.
template<typename F> void TypeCheck::LaterOperands(F f) {
    for (size_t k = 0; k < cur.nodepath.size(); k++) {
        auto &e = cur.nodepath[k];
        auto last = k + 1 == cur.nodepath.size();
        auto i = 0;
        ForOperands(e.node, [&](Node *ch, HoldKind) {
            auto at = i++;
            if (at > e.pos || (last && at == e.pos)) f(ch, e.frame);
        });
        if (last) continue;
        // Not of the call the path ends at: the point is its callee's effects,
        // and what the block reads after those the callee's own check judged.
        if (auto c = Is<Call>(e.node); c && c->trailing) f(c->trailing, e.frame);
        AfterHead(e.node, cur.nodepath[k + 1].node, [&](Node *p) { f(p, e.frame); });
    }
}

// What construct n runs after its head -- an if's condition, a match's
// scrutinee, a for's sequence, a while's condition -- where `next` is the
// node being checked inside it: while that is the head, every part the head
// leads to; while it is one of those parts, nothing more of n, since the
// other branches do not run.
template<typename F> void TypeCheck::AfterHead(Node *n, Node *next, F f) {
    if (auto fi = Is<IfExpr>(n)) {
        if (next != fi->cond) return;
        f(fi->thenb);
        if (fi->elseb) f(fi->elseb);
    } else if (auto m = Is<MatchExpr>(n)) {
        if (next != m->scrutinee) return;
        for (auto &arm : m->arms) f(arm.body);
    } else if (auto fl = Is<ForLoop>(n)) {
        auto r = Is<RangeExpr>(fl->iter);
        if (r && next == r->lo) f(r->hi);
        if (next == fl->iter || (r && (next == r->lo || next == r->hi))) f(fl->body);
    } else if (auto w = Is<While>(n)) {
        if (next == w->cond) f(w->body);
    }
}

// The root bounding the references inside a holder value: what was
// derived for it, else the value's own root (a temporary's outlives nothing).
inline VarDef *TypeCheck::HolderRootOf(const Val &v) { return ContentsOf(v).Root(); }

// A `const for` field accessor over fields<T> (`owner`) names a field of a
// value of type T, a struct or a variant type, alone; one in a literal of a
// variant (`lit`) belongs to that variant whichever mode the literal
// settles to (spec §6.5).
inline void TypeCheck::CheckAccessorOwner(Node *at, TypeExpr *owner, TypeExpr *t,
                                          StructLit *lit) {
    if (!owner) return;
    auto owned = lit && owner->kind == TY_VARIANT
                     ? lit->variant && owner->var->variant == lit->variant &&
                           TypeArgsEq(owner->var->adt->enu->args, lit->einst->args)
                     : TypeEq(ast.PlainOf(t), owner);
    if (!owned)
        Error(at, cat("const for accessor belongs to ", TypeStr(owner), ", not ", TypeStr(t)));
}

// Field / builtin-property resolution on an lvalue path, whose accessor the
// caller has checked (CheckAccessorOwner).
inline void TypeCheck::ResolveMemberLValue(LVal &lv, Dot *d) {
    auto t = lv.type;
    // Steps the path into the named field of a field run; a frame
    // object's resizable tail has a header of its own to address (C.2).
    auto step = [&](const vector<Field> &fields, const vector<TypeExpr *> &ftypes,
                    bool inframe) {
        for (auto i = 0; i < (int)fields.size(); i++) {
            auto &f = fields[i];
            if (f.ispad || f.name != d->name) continue;
            d->fieldidx = i;
            if (lv.type->cq) lv.writable = lv.parwritable = false;   // A field of a const value.
            lv.letbound = f.isconst;
            lv.letname = f.name;
            lv.type = ftypes[i];
            lv.var = nullptr;
            lv.fromstorage = true;
            lv.isslot = true;
            lv.fotail = inframe && ClassOf(lv.type) == SC_RESIZABLE;
            lv.isvarint = lv.type->kind == TY_INT && lv.type->intstorage == IS_VARINT;
            return true;
        }
        return false;
    };
    if (t->kind == TY_STRUCT) {
        auto inst = GetStructInst(t);
        if (inst->st->isroot) {
            if (step(inst->st->fields, inst->ftypes, true)) {
                StepIntoField(lv, t, d->fieldidx);
                return;
            }
        } else if (step(inst->st->fields, inst->ftypes, FieldsInFrame(d))) return;
        if (inst->st->broken) throw Abandoned {};
        Error(d, cat("struct ", inst->st->name, " has no field ", d->name));
    }
    if (t->kind == TY_VARIANT) {
        auto inst = GetEnumInst(t->var->adt);
        auto vi = inst->en->VariantIndex(t->var->variant);
        if (step(t->var->variant->fields, inst->vftypes[vi], false)) return;
        Error(d, cat("variant ", inst->en->name, ".", t->var->variant->name,
                     " has no field ", d->name));
    }
    // A member of an exemplar's opaque value (CheckExemplars) is one more,
    // of a type that all of them share: what it is, only a call could say.
    if (IsOpaque(t)) {
        if (t->cq) lv.writable = lv.parwritable = false;
        lv.letbound = lv.fotail = lv.isvarint = false;
        lv.type = OpaqueMember();
        lv.var = nullptr;
        lv.fromstorage = true;
        lv.isslot = true;
        return;
    }
    Error(d, cat("no field access on a value of type ", TypeStr(t)));
}

// ------------------------------------------------------------------
// Values: the per-node dispatch plus the implicit-conversion rules.

// References are transparent: load the pointee unless the destination
// wants the reference itself. Optionals never decay (narrow first).
inline Val TypeCheck::DecayRef(const Val &v) {
    if (!IsPlainRef(v.type)) return v;
    Val r;
    r.type = LoadType(v.type->ref->sub);
    r.pointee = true;
    // A slice is the one its slot holds, as writable as that is, and the
    // slot is where the reference points (Val::slot). Any other pointee
    // lies where the reference points, as writable as the reference, as a
    // path crossing it is (DerefLValue, §9.5): a format hook taking it by
    // reference is handed it there (§3.7), and a slice a construct joins an
    // array into views it there (§6.4). But a varint, written only at
    // construction (§3.6), loads as the i64 it decodes to, which no hook
    // may write. A compound pointee value keeps the container info,
    // harmless, though crossing the reference drops where the reference was
    // read out of (RootAlt::slotread, classread). A holder holds what was
    // stored where the reference points, as one read out of a container
    // does (ContainerRead).
    auto slotloaded = false;
    if (r.type->kind == TY_SLICE) {
        auto sv = SlotView(v, r.type);
        ParSlotLoaded(v, sv, nullptr);
        slotloaded = sv.parloaded;
        r.TakeAlts(sv);
        r.writable = sv.writable;
        r.byteview = sv.byteview;
        r.freshview = sv.freshview;
        r.slot = v;
        r.hasslot = true;
    } else {
        r.TakeAlts(v);
        r.ClearReads();
        r.writable = v.writable && !IsVarintT(v.type->ref->sub);
        r.byteview = HoldsPlainRef(r.type) && LoadsByteView(v, r.type);
        if (HoldsPlainRef(r.type)) {
            r.contents = HeldAt(r);
            r.holderset = true;
            r.holderfrom = HolderSource(r);
            MarkClassCopy(r);
        }
    }
    r.isvarint = IsVarintT(v.type->ref->sub);
    r.basevar = v.basevar;
    r.throughload = v.throughload;
    // The pointee of a captured reference is the parent's storage (§11.3),
    // as that of a reference loaded out of the parent's storage is.
    if (v.parcapt) {
        r.parcapt = v.parcapt;
        r.parwritable = r.writable;
        r.writable = false;
        if (r.hasslot) r.slot.writable = false;
    }
    if (v.parloaded || slotloaded) {
        r.parloaded = true;
        r.writable = false;
        if (r.hasslot) r.slot.writable = false;
    }
    return r;
}

// Does dt consume a reference value as-is (so no decay before fitting)?
inline bool TypeCheck::KeepsRef(const Val &v, TypeExpr *dt) {
    if (!IsPlainRef(v.type)) return true;  // Nothing to decay.
    if (dt->kind == TY_REF) return true;   // Binding (plain/optional/relative).
    // A whole (pointee) array meeting a slice of its element type (§3.10).
    if (dt->kind == TY_SLICE && v.type->ref->sub->kind == TY_ARRAY) return true;
    return false;
}

// An lvalue of a reference destination's pointee type binds by reference
// (§4.1): the node becomes `&node`, as if written, so every later pass
// sees an ordinary reference argument. `writes`: something may write
// through the reference, which is not so of an identity comparison's,
// index_of's, or one bound to a `const T&`.
inline Node *TypeCheck::AutoRef(Node *n, Val &v, bool writes) {
    if (!Referenceable(n, v)) NoResizableRef(n);
    if (auto id = Is<Ident>(n); id && id->vdef && writes && v.writable)
        NoteWritableRef(id->vdef, n);
    auto u = ast.New<Unary>(n->line, T_BITAND, n);
    u->synth = true;
    u->writes = writes;
    SlotRoots(v);
    v.type = ast.RefTo(ast.PlainOf(StorageType(v)), n->line);
    v.type->cq = !v.writable;   // The reference carries a const value's qualifier.
    v.lvalue = false;
    u->exprtype = v.type;
    return u;
}

// A slice lvalue bound by reference: the reference names the slot, so it is
// rooted where the slot lies, as `&` of it is (§3.8), not where the slice
// points (Val::slot), and is as writable as `&` of it: a callee re-points no
// slot of a by-value binder, of a `const` value or of one reached through a
// `const T&` (§9.5). A field's or an element's slice is writable unless its
// type says `const`, which a load through the reference sees (SlotView), so
// there the path alone says.
inline void TypeCheck::SlotRoots(Val &v) {
    if (!v.hasslot || v.type->kind != TY_SLICE) return;
    v.held = v;
    v.hasheld = true;
    v.TakeAlts(v.slot);
    v.writable = v.slot.writable;
    v.hasslot = false;
    for (auto &a : v.alts)
        if (auto sv = SliceVarOf(a.root)) sv->slotref = true;
}

// The type of the storage lvalue v denotes, or each branch of a construct v
// does (Val::storagebranches), which a reference to it points at: its
// value's, but for varint storage, whose value is the i64 it decodes to
// (§3.6).
inline TypeExpr *TypeCheck::StorageType(const Val &v) {
    return (v.lvalue || v.storagebranches) && v.isvarint ? ast.inttypes[IS_VARINT] : v.type;
}

inline bool TypeCheck::BindsRef(const Val &v, TypeExpr *dt) {
    if (dt->kind != TY_REF || !v.lvalue || v.type->kind == TY_REF || v.isnull) return false;
    // A reference to a linear value's storage borrows it, as its plain type.
    auto st = StorageType(v);
    return TypeEq(st->lq && st->kind != TY_SLICE ? ast.BorrowedOf(st) : st, dt->ref->sub);
}

inline bool TypeCheck::IsNonFixedLValue(const Val &v) {
    return v.lvalue && !IsRefOrSlice(v.type) && ClassOf(v.type) != SC_FIXED;
}

// A reference to a non-fixed value denotes a non-fixed lvalue (§3.8). A
// varint pointee loads as the i64 it decodes to, a fixed-size value.
inline bool TypeCheck::IsNonFixedRef(const Val &v) {
    return IsPlainRef(v.type) && ClassOf(LoadType(v.type->ref->sub)) != SC_FIXED;
}

// Whether a resizable-valued path has a header of its own to reference
// (C.2): a variable, or the tail of a frame object.
inline bool TypeCheck::Referenceable(Node *n, const Val &v) {
    if (ClassOf(v.type) != SC_RESIZABLE) return true;
    if (Is<Ident>(n)) return true;
    auto d = Is<Dot>(n);
    return d && FieldsInFrame(d);
}

// Whether the struct d steps into is a frame object held as one (C.2): a
// variable, a reference's pointee, a temporary, or the tail of a frame
// object held so in turn. As the tail of a value that is not a frame object
// it is bytes of that value, and its own tail has no header either.
inline bool TypeCheck::FieldsInFrame(Dot *d) {
    auto ot = d->obj->exprtype;
    if (!ot) return false;
    auto pointee = ot->kind == TY_REF;
    if (pointee) ot = ot->ref->sub;
    if (ot->kind != TY_STRUCT) return false;
    if (ot->struc->st->isroot) return true;
    if (!GetStructInst(ot)->frameobj) return false;
    auto od = Is<Dot>(d->obj);
    return pointee || !od || FieldsInFrame(od);
}

// A reference to a resizable value is a reference to its header (C.2), and
// only a variable and a frame object's tail have one of their own.
[[noreturn]] inline void TypeCheck::NoResizableRef(Node *at) {
    Error(at, "cannot reference a resizable value nested in a variable-size prefix "
              "or an ADT payload; reference the owning variable instead");
}

inline bool TypeCheck::UserRefOf(Node *n) {
    auto u = Is<Unary>(n);
    return u && u->op == T_BITAND && !u->synth;
}

// A non-fixed value reaches a value destination only as an rvalue or an
// explicit copy (§4.1): an lvalue, or a reference to one, is never copied
// implicitly. A function's own local is moved by `return`, or as its body's
// final expression.
inline bool TypeCheck::ImplicitCopy(const Val &v, Node *n, TypeExpr *dt) {
    if (!reachable) return false;
    if (IsRefOrSlice(dt) || dt->kind == TY_VOID) return false;
    if (ClassOf(dt) == SC_FIXED) return false;
    auto src = IsPlainRef(v.type) ? v.type->ref->sub : v.type;
    // A varint is read as the i64 it decodes to (§3.6), like any scalar.
    if (ClassOf(src) == SC_FIXED || IsVarintT(src)) return false;
    if (!v.lvalue && !IsPlainRef(v.type)) return false;
    if (inreturn && v.lvalue && IsOwnLocal(n)) return false;
    return true;
}

inline void TypeCheck::ImplicitCopyError(Node *n) {
    auto u = Is<Unary>(n);
    auto what = ExprStr(u && u->op == T_BITAND ? u->child : n);
    Error(n, cat(what, " is not fixed-size and is not copied implicitly (§4.1): pass copy(",
                 what, ") for a copy, or bind it by reference"));
}

// A branch `&x` of a fixed-size x whose construct copies it (§4.1).
inline void TypeCheck::RefCopyWarning(Node *n) {
    auto what = ExprStr(Is<Unary>(n)->child);
    Warn(n, cat("redundant &: the construct's value is a copy of ", what, " either way (§4.1); "
                "a reference-typed binding binds ", what, " without it"));
}

// A branch's value v whose construct has no destination type: the
// construct's value is a copy of it, of type dt, which non-fixed storage, or
// a reference to it, reaches only through copy(x), as at a value destination
// (§4.1). On an argument's path (argpath) a reference parameter may yet bind
// the branch by reference instead, where it is storage of any size class or
// a reference, and on a construct's first check of its branches (joinpath)
// they may yet join as a slice; `out`, the value the branch gives its
// construct, notes both for that argument or construct.
inline void TypeCheck::CheckBranchCopy(const Val &v, Node *n, TypeExpr *dt, Val &out) {
    out.storagebranches = v.storagebranches || (v.lvalue && Referenceable(n, v)) ||
                          IsPlainRef(v.type);
    out.implicitcopy = v.implicitcopy;
    out.refcopies = v.refcopies;
    if (!ImplicitCopy(v, n, dt)) return;
    if (argpath != n && joinpath != n) ImplicitCopyError(n);
    if (!out.implicitcopy) out.implicitcopy = n;
}

// A local of the function being checked, which its return moves (§4.1).
inline bool TypeCheck::IsOwnLocal(Node *n) {
    auto id = Is<Ident>(n);
    return id && id->vdef && !id->vdef->isglobal && id->vdef->ownerspec == frames.back().spec;
}

// A value that tspec's result type is inferred from (§7.1) is taken as an
// un-annotated `let` takes its initializer (§3.8, §4.1): an explicit `&x`
// keeps its reference, a reference to a non-fixed value stays that
// reference, and a non-fixed lvalue is returned by reference, except the
// function's own local, which the return moves. Storage that does not
// outlive the function cannot be returned by reference, and a non-fixed
// value in it is not copied implicitly either.
inline Val TypeCheck::CheckInferredResult(Node *&n, FnSpec *tspec) {
    if (auto u = Is<Unary>(n); UserRefOf(n)) {
        auto v = CheckV(n, nullptr);
        n->exprtype = v.type;
        if (IsNonFixedRef(v) && !IsOwnLocal(u->child))
            Warn(n, cat("redundant &: ", ExprStr(u->child),
                        " is returned by reference without it (§4.1)"));
        return v;
    }
    auto v = CheckValue(n, nullptr, false, false, true);
    if (IsUntypedEmptyArray(v.type))
        Error(n, "cannot infer the element type of []: an omitted result type is taken from "
                 "the value returned (§7.1); declare the function's result type");
    if (IsNonFixedLValue(v) && !IsOwnLocal(n)) n = AutoRef(n, v);
    // A linear value returned is the caller's from here on: one nothing holds
    // yet, where the result type is inferred (LinearVarNamed).
    if (v.type && !v.isnull && !v.emptyarr && (linearused || v.type->lq) && HoldsLinear(v.type)) {
        if (auto src = LinearVarNamed(n); src && !v.pointee)
            Error(n, cat("the result type of ", tspec->sf->name, " is inferred, which does not "
                         "say that the linear value ", src->name, " holds moves out: declare it "
                         "(-> ", TypeStr(v.type), ")"));
        ConsumeLinear(n, v.pointee);
    }
    // All of a multi-value call's results are forwarded, as they are.
    if (auto c = Is<Call>(n); c && c->rettypes.size() > 1) return v;
    NoRelRefCopy(n, v.type);
    if (reachable && IsNonFixedRef(v)) {
        auto dies = v.Any([&](const RootAlt &a) {
            return (a.root && a.root->ownerspec == tspec) || IsTemp(a.root);
        });
        if (dies) {
            auto what = ExprStr(n);
            Error(n, cat(what, " is not fixed-size and is not copied implicitly (§4.1), and "
                         "its storage does not outlive this function: return copy(", what,
                         ")"));
        }
    }
    return v;
}

// The whole of array-valued n as a slice: `n[..]`, synthesized for an
// equality between array kinds (§4.5), and for an operator's result where a
// slice or an array of another kind goes (CheckValue).
inline Node *TypeCheck::WholeSlice(Node *n) {
    auto se = ast.New<SliceExpr>(n->line, n);
    se->end = n->end;
    se->cmpview = true;
    return se;
}

// A value meeting a destination of type `expected` (null or void: none).
// Argument position (`callsite`) leaves the redundant-& warning to the call's
// own resolution, where an explicit & may have picked the overload. A
// variable whose type is `inferred` from the value is no destination type
// either, but binds a reference to a non-fixed value rather than copying the
// pointee (§3.8, §4.1). `branchcopy`: n is a branch's value whose construct
// has no destination type, which copies it (CheckBranchCopy), and `expected`
// at most the type an earlier break gave the construct.
inline Val TypeCheck::CheckValue(Node *&n, TypeExpr *expected, bool callsite, bool branchcopy,
                                 bool inferred) {
    auto orig = n;
    auto v = CheckV(n, expected);
    // An argument's casts are its call's to judge (JudgeCallCasts).
    if (!callsite) JudgeCastAt(orig, expected && expected->kind != TY_VOID ? expected : nullptr, v);
    // A nominal default is an ordinary construction at this destination,
    // including relative fields; do not turn it into a copied call result.
    if (auto c = Is<Call>(n); c && c->builtin == B_DEFAULT &&
        v.type->kind != TY_ARRAY && Is<StructLit>(c->defaultinit)) {
        n = c->defaultinit;
        // The destination takes the literal, so its pending obligation follows it.
        auto &f = cur.linearfresh;
        std::replace(f.begin(), f.end(), orig, n);
    }
    // A linear value (§5.5) meets no destination type
    // here as what it is where a variable or a fresh value gives it, which
    // whatever takes it consumes: a handle stays the reference it is. Read
    // out of other storage it is a borrow, of its plain type.
    auto linearval = (linearused || (v.type && v.type->lq)) && v.type && !v.isnull && !v.emptyarr &&
                  HoldsLinear(v.type);
    auto keeplinear = false;
    if (linearval && (!expected || expected->kind == TY_VOID)) {
        if (!LinearPlace(n)) keeplinear = IsPlainRef(v.type);
        else if (v.type->lq) v.type = ast.BorrowedOf(v.type);
    }
    auto dt = expected && expected->kind != TY_VOID ? expected
                                                    : keeplinear ? v.type : DecayedType(v);
    // An argument's parameter may bind the branch by reference instead, which
    // makes the & redundant another way: the argument's check against it
    // says which (argpath, RefCopyWarnings).
    auto refcopy = branchcopy && UserRefOf(n) && IsPlainRef(v.type) && !KeepsRef(v, dt) &&
                   ClassOf(dt) == SC_FIXED;
    if (refcopy && argpath != n) RefCopyWarning(n);
    Val copied;
    if (!expected || expected->kind == TY_VOID) {
        if (branchcopy) CheckBranchCopy(v, n, dt, copied);
        if (!keeplinear && (!inferred || !IsNonFixedRef(v))) v = DecayRef(v);
        // A branch's value becomes its construct's: a move.
        if (linearval && branchcopy && HoldsLinear(v.type)) ConsumeLinear(n, v.pointee);
    } else {
        if (!callsite && expected->kind == TY_REF && UserRefOf(n))
            Warn(n, cat("redundant &: ", ExprStr(Is<Unary>(n)->child),
                        " binds by reference here without it (§4.1)"));
        if (BindsRef(v, expected)) n = AutoRef(n, v, !expected->cq);
        if (branchcopy) CheckBranchCopy(v, n, expected, copied);
        else RequireCopyable(v, n, expected);
        if (!KeepsRef(v, expected)) v = DecayRef(v);
        auto from = LoadType(v.type);
        auto litfloat = v.litfloat;
        // What the destination takes over, where its type holds an
        // obligation; any other destination borrows (FitsAt).
        auto moved = linearval && !v.isnull && HoldsLinear(v.type);
        auto viaref = v.pointee;
        MustFit(v, n, expected);
        NoRelRefCopy(n, expected);
        NoLimitedLinkDrop(n, from, expected);
        if (moved && reachable && HoldsLinear(expected)) ConsumeLinear(n, viaref);
        // A slice of an operator's array result (§3.10), or an array of
        // another kind constructed from it (§4.2): the operator node keeps
        // the array type, which nothing else says it computes.
        if (from->kind == TY_ARRAY && (Is<Binary>(n) || Is<Unary>(n)) &&
            (v.type->kind == TY_SLICE || (v.type->kind == TY_ARRAY && !TypeEq(from, v.type)))) {
            n->exprtype = from;
            n = WholeSlice(n);
        }
        if (reachable && expected->kind == TY_FLT) {
            if (IsIntT(from)) ToFloat(n, from, expected);
            else if (litfloat && !TypeEq(from, expected)) RetypeFlex(n, expected);
        }
    }
    if (refcopy && argpath == n) copied.refcopies.push_back(n);
    v.storagebranches = copied.storagebranches;
    v.implicitcopy = copied.implicitcopy;
    v.refcopies = std::move(copied.refcopies);
    n->exprtype = v.type;
    RecordVal(n, v);
    return v;
}

// The same, with `d` as the destination the value constructs into.
inline Val TypeCheck::CheckValueAt(Node *&n, TypeExpr *expected, Dest d, bool callsite) {
    DestScope ds(*this, d);
    return CheckValue(n, expected, callsite);
}

// An operand of an operator: always the pointee.
inline Val TypeCheck::Operand(Node *n, bool optindex) {
    DestScope ds(*this, Dest {});
    auto v = DecayRef(CheckV(n, nullptr));
    // An operator reads a linear value, which borrows it.
    if (v.type && v.type->lq) v.type = ast.BorrowedOf(v.type);
    n->exprtype = v.type;
    // An operator computes with the number an index type holds (§3.11), so
    // nothing it computes is one. The operand keeps its type for the
    // bounds-check pass, which an index operand's is for.
    if (IsIndexOpt(v.type)) {
        // It may be null, which only == and != have a meaning for.
        if (!optindex) OptIndexError(n, v.type);
    } else if (IsIndexT(v.type)) {
        v.type = ast.NoIndex(v.type);
    }
    return v;
}

// What is wrong with an optional index used as a number, or as an index,
// where nothing shows it is not null (§3.11).
inline string TypeCheck::OptIndexWhy(Node *at, TypeExpr *t) {
    string how = " must be known not to be null before use";
    auto id = at ? Is<Ident>(at) : nullptr;
    if (at && (Is<Dot>(at) || Is<Index>(at) || Is<Call>(at) ||
               (id && id->vdef && (id->vdef->isglobal || !IsIndexOpt(id->vdef->type)))))
        return cat("a ", TypeStr(t), how, ", and only a local is narrowed by a test: bind `",
                   ExprStr(at), "` to a local and test that, or convert it with `as (",
                   TypeStr(ast.IndexTypeOf(t->intstorage, t->ix->arr, false, t->line)),
                   ")`, which aborts on null (§3.11)");
    if (id && id->vdef && id->vdef->refwrite)
        return cat("a ", TypeStr(t), how, ", which a test does not show of ", id->name,
                   ": the writable reference bound to it at ",
                   Where(id->vdef->refwrite->line), " may make it null; test a copy (§3.11)");
    return cat("a ", TypeStr(t), how, " (if/while/guard/assert, §3.11)");
}

// n, whose value is v, in a place that asks for a truth value: an optional
// index there is its null test, which is what the node becomes. A variable a
// test already narrowed is still one (§3.8).
inline bool TypeCheck::TestOptIndex(Node *&n, const Val &v) {
    auto id = Is<Ident>(n);
    auto t = DecayedType(v);
    if (id && id->vdef && IsIndexOpt(id->vdef->type)) t = id->vdef->type;
    if (!IsIndexOpt(t)) return false;
    auto null = ast.New<NullLit>(n->line);
    null->exprtype = t;
    auto test = ast.New<Binary>(n->line, T_NEQ, n, null);
    test->exprtype = ast.booltype;
    n = test;
    return true;
}

// reject a constant that violates the refinement predicate of dt
// (`type Month = u8 where self >= 1 && self <= 12;`). Non-constant values are
// accepted; the refinement is a compile-time contract on constants only.
inline void CheckRefinementConstant(TypeCheck &tc, const Val &v, TypeExpr *dt, Node *n) {
    auto a = dt ? dt->refine : nullptr;
    if (!a) return;
    RVal self;
    if (v.ck == CK_INT) {
        self.kind = RVal::RK_INT;
        self.i = v.ival;
        self.uns = v.uns;
    } else if (v.ck == CK_FLT) {
        self.kind = RVal::RK_FLT;
        self.f = v.fval;
    } else if (auto b = Is<BoolLit>(n)) {
        self.kind = RVal::RK_BOOL;
        self.b = b->val;
    } else if (dt && dt->kind == TY_BOOL) {
        // A boolean constant expression (`!true`, `1 < 2`): fold it with the
        // same compile-time evaluator so the predicate sees its value.
        RVal probe;
        if (!EvalRefinement(n, self, probe) || probe.kind != RVal::RK_BOOL) return;
        self = probe;
    } else {
        return;
    }
    // A refinement declared over another refinement carries both predicates.
    for (auto cur = a; cur; cur = cur->refinebase) {
        if (!cur->where) continue;
        RVal out;
        if (!EvalRefinement(cur->where, self, out) || out.kind != RVal::RK_BOOL) continue;
        if (!out.b)
            tc.Error(n, cat("value ", RValText(self),
                            " does not satisfy the refinement of type ", cur->qname));
    }
}

inline void TypeCheck::MustFit(Val &v, Node *n, TypeExpr *dt) {
    FlagScope recording(recordingrelative, true);
    auto vt = DecayedType(v);
    if (vt->kind == TY_ARRAY && vt->arr->akind == A_FIXED)
        CheckArrayCount(n, dt, ArraySize(vt->arr));
    if (!reachable) return;  // A diverging operand fits anything.
    fitfail.clear();
    fitnode = n;
    auto from = LoadType(v.type);
    if (FitsAt(v, dt)) {
        if (v.isnull) {
            RetypeBranches(n, dt);
        } else if (IsIntT(dt) && !TypeEq(from, dt)) {
            RelyOnNamed(v, n);
            if (v.flexint && dt->intstorage != IS_VARINT) RetypeFlexInt(n, dt);
        } else if (IsF32(dt) && from->kind == TY_FLT && !IsF32(from)) {
            RelyOnNamed(v, n);
        }
        CheckRefinementConstant(*this, v, dt, n);
    } else {
        // A type naming nothing fits nothing, which is the consequence of
        // the error reported at the name.
        if (!ast.unknowntypes.empty() && (MentionsUnknown(dt) || MentionsUnknown(v.type)))
            throw Abandoned {};
        if (!fitfail.empty()) Error(n, fitfail);
        auto got = dt->kind == TY_REF ? StorageType(v) : v.type;
        string hint;
        if (v.type->kind == TY_INT && dt->kind == TY_INT)
            hint = " (narrowing and sign changes require an explicit `as`)";
        else if (v.type->kind == TY_FLT && dt->kind == TY_INT)
            hint = " (a float converts to an integer only with an explicit `as`)";
        else if (v.type->kind == TY_FLT && !IsF32(v.type) && IsF32(dt)) {
            hint = " (f64 to f32 requires an explicit `as f32` to round the value)";
            // Context refines only unconstrained floating generic calls.
            // A typed argument, explicit type argument or overload boundary
            // may still have committed this result to f64 (§7.7).
            if (auto c = Is<Call>(n); c && c->spec && !c->spec->bindings.empty())
                Append(hint, "; this generic call has committed to f64; choose f32 before "
                             "a typed argument, explicit type argument or overload commits "
                             "the computation");
        }
        Error(n, cat("expected a value of type ", TypeStr(dt), ", got ", TypeStr(got), hint));
    }
}

// The implicit adaptations legal at construction/assignment sites (§6.3,
// §3.1, §3.7, §3.10). On success v.type becomes dt. Also the enforcement
// point of the store rule (§9.2): a reference/slice stored into storage
// owned by curdst must be rooted at least as shallow (call-site argument
// slots pass curdst null: parameters always die before their arguments'
// roots).
inline bool TypeCheck::FitsAt(Val &v, TypeExpr *dt) {
    if (!dt->lq && !(v.type && v.type->lq)) return FitsPlain(v, dt);
    // Linear values (§5.5): a destination that is not
    // linear borrows a linear value, as its plain type. A linear destination
    // takes a linear value, a null or a [], which hold nothing, and in a
    // trusted fn a plain value, whose obligation begins there.
    if (!dt->lq) {
        if (!BindsRef(v, dt)) v.type = ast.BorrowedOf(v.type);
        return FitsPlain(v, dt);
    }
    if (!v.type->lq && !v.isnull && !v.emptyarr && !InTrusted()) {
        fitfail = cat("expected a linear value of type ", TypeStr(dt), ", got a ",
                      TypeStr(BindsRef(v, ast.BorrowedOf(dt)) ? ast.BorrowedOf(dt) : v.type),
                      ", which carries no obligation: only a function declared to return a "
                      "linear value, or a trusted fn, makes one");
        return false;
    }
    if (v.type->lq) v.type = ast.BorrowedOf(v.type);
    if (!FitsPlain(v, ast.BorrowedOf(dt))) return false;
    v.type = dt;
    return true;
}

inline bool TypeCheck::FitsPlain(Val &v, TypeExpr *dt) {
    auto t = v.type;
    // An lvalue at a reference destination is the reference to it (§4.1),
    // a `const T&` where the lvalue is read-only (§9.5).
    if (BindsRef(v, dt)) {
        SlotRoots(v);
        t = v.type = ast.RefTo(ast.PlainOf(StorageType(v)), dt->line);
        v.type->cq = !v.writable;
        v.lvalue = false;
    }
    // The null literal fits any optional (plain or relative).
    if (v.isnull) {
        if (IsOptional(dt) || IsIndexOpt(dt)) { v.type = dt; return true; }
        fitfail = cat("null is only a value of optional types, not ", TypeStr(dt));
        return false;
    }
    // An array where a slice of its element type is expected is the whole
    // array as a slice (§3.10), where it is stored, and through a reference
    // where the reference points: a `const` one where the array is read-only,
    // which the rules below then judge as any slice (§9.2, §9.5).
    if (dt->kind == TY_SLICE) {
        auto at = IsPlainRef(t) && t->ref->sub->kind == TY_ARRAY ? t->ref->sub : t;
        if (at->kind == TY_ARRAY && TypeEq(at->arr->sub, dt->sub)) {
            if (at != t) v.ClearReads();   // As DerefLValue.
            t = v.type = ast.SliceOf(at->arr->sub, dt->line);
            t->cq = !v.writable;
            v.lvalue = false;
            v.reusable = 0;   // A view of a pool is not the pool, as a[..] is not.
        }
    }
    // The store rule (§9.2) applies to a reference or slice, and to a value
    // holding references or slices by value (a struct with a slice field),
    // whose contents are bounded by its holder root.
    // Constness (§9.5): a read-only reference or slice lands in a slot only
    // if the slot's type says `const`, which is what a later read of the
    // slot then sees; a parameter or result takes either and is read-only
    // in that instantiation.
    if (IsRefOrSlice(dt) && IsRefOrSlice(t) && !v.writable && !dt->cq && constslot) {
        fitfail = cat("storing a read-only ", dt->kind == TY_SLICE ? "slice" : "reference",
                      " of type ", TypeStr(t),
                      t->cq ? "" : " (read-only in this instantiation)",
                      " in a slot of type ", TypeStr(dt), " (§9.5); declare the slot const");
        return false;
    }
    auto holder = !IsRefOrSlice(dt) && !IsRefOrSlice(t) && HoldsPlainRef(dt);
    // Argument slots pass no destination (parameters die before their
    // arguments' roots); an element or field being constructed does.
    if (((IsRefOrSlice(dt) && IsRefOrSlice(t)) || holder) && !curdst.roots.None()) {
        const Roots &roots = holder ? ContentsOf(v) : v.AsRoots();
        // An inexact destination root only bounds the storage the slot is
        // in: that may be any storage there or further out that can hold
        // what the destination's path reached (Dest::reached), which holds
        // the slot by value, so its owner holds one too (ShrinkTargets). What
        // can hold that can hold the slot, so of the storage the slot's type
        // admits, this leaves out only what cannot be its owner. Each place
        // the value may point must outlive each (§9.2).
        auto reached = curdst.reached ? curdst.reached : dt;
        auto dsts = ShrinkTargets(curdst.roots, reached, curdst.slot);
        for (auto &a : roots.alts) {
            for (auto &d : dsts) {
                if (Depth(a.root) <= Depth(d.root)) continue;
                fitfail = cat("storing a reference rooted at ",
                              a.root ? a.root->name : string_view("static data"),
                              ", which does not outlive the destination");
                if (!curdst.roots.Exact())
                    Append(fitfail, ": it is reached through a reference that may point into ",
                           TargetStr(d));
                Append(fitfail, " (§9.2)");
                return false;
            }
        }
        // Binding a global reference or slice variable stores into a global
        // (§5.2).
        if (!curdst.varbind || curdst.roots.None() || curdst.roots.Root()->isglobal) {
            auto reach = false;
            if (auto gs = StoredIntoGrowShrink(v, roots, t, holder, &reach)) {
                fitfail = NeverStoredError(gs, MayPointWording(roots, gs), reach);
                return false;
            }
        }
        // Rebinding one of this activation's own variables is not a store
        // that could outlive it: what the variable is bound to came from
        // an activation that outlives this one, as the first binding did.
        auto spec = CurRealFrame().spec;
        auto ownvar = curdst.varbind && curdst.roots.Exact() &&
                      curdst.roots.Root()->ownerspec == spec;
        if (!CycleStorable(roots) && spec && !ownvar && (spec->incycle || spec->sf->isrec)) {
            // A threaded parameter class may be stored while it stays
            // threaded, and only where every activation's store lands in
            // the same storage: a parameter's class the slot may be in must
            // stay threaded too. A store into storage outside the cycle is
            // mapped through the entry call's arguments alone, so it takes no
            // class a call back into the cycle may pass storage they do not
            // name (ThreadedElsewhere). A function the cycle's rounds found
            // to be in it by a call back into the cycle (FnSpec::joinedat) is
            // in it from its first statement.
            auto joined = !spec->sf->isrec && spec->joinedat.line > 0
                              ? cat(spec->sf->name, " calls into its recursive cycle at ",
                                    Where(spec->joinedat))
                              : string();
            auto outside = any_of(dsts.begin(), dsts.end(),
                                  [&](const ShrinkTarget &d) { return CycleStorable(d.root); });
            for (auto &a : roots.alts) {
                if (CycleStorable(a.root) ||
                    (ThreadStorable(a.root) && !(outside && ThreadedElsewhere(a.root))))
                    continue;
                fitfail = CycleStoreError(a.root, joined);
                return false;
            }
            for (auto &d : dsts) {
                if (ThreadedChain(d.root)) continue;
                fitfail = CycleStoreError(d.root, joined);
                return false;
            }
        }
        // Each storage the slot may be in holds the value from here on; a
        // reference or slice variable itself holds it as its binding, which
        // for a global is a store all the same (CheckGlobalShrinks).
        if (!curdst.varbind) {
            for (auto &d : dsts) {
                if (holder) {
                    // A literal's fields were each recorded as they were
                    // stored; a whole-value event for it would only be a
                    // looser copy.
                    if (!Is<StructLit>(fitnode) && !Is<ArrayLit>(fitnode))
                        RecordStore(d.root, roots, v.byteview, nullptr, v.holderfrom, reached,
                                    d.bound);
                } else {
                    RecordStore(d.root, roots, v.byteview, PointeeOf(t), nullptr, reached,
                                d.bound, curdst.slot,
                                t->kind == TY_REF && PointeeOf(t)->kind == TY_SLICE);
                    if (curdst.slot)
                        StoreIntoSlot(fitnode, d.root, d.bound, dt, v,
                                      curdst.roots.Exact()
                                          ? " through a reference"
                                          : " through a reference that may name it");
                }
            }
        } else if (curdst.roots.Exact() && curdst.roots.Root()->isglobal) {
            NoteGlobalBinding(curdst.roots.Root(), roots, v.byteview, PointeeOf(t),
                              fitnode ? fitnode->line : Line {});
        }
    }
    // A nonfixed result of another array kind may hold links its callee
    // stored between its elements, which a shrink of a grow-shrink array
    // would leave naming freed elements (§5.2). A grow-shrink result never
    // does, since the store rule kept them out of it.
    if (dt->kind == TY_ARRAY && dt->arr->akind == A_GROWSHRINK && t->kind == TY_ARRAY &&
        t->arr->akind != A_GROWSHRINK && t->arr->akind != A_FIXED &&
        HasRelRefT(dt->arr->sub)) {
        fitfail = cat(TypeStr(t), " cannot be received as ", TypeStr(dt),
                      ": a link stored between its elements would name one a shrink frees "
                      "(§5.2); build it as ", TypeStr(dt), ", or receive another kind of array");
        return false;
    }
    // A value other than a reference or slice is stored whole, so whether
    // its contents are read-only is for the slot's type to say (§9.5):
    // `const` is added implicitly, and a copy of a const value is a fresh
    // one. A reference's or slice's own qualifier is about its pointee.
    if (IsRefOrSlice(dt) ? TypeEq(t, dt) : TopConstEq(t, dt)) { v.type = dt; return true; }
    // An optional index is no number, and an index only once it is known
    // not to be null.
    if (IsIndexOpt(t) && (IsIntT(dt) || dt->kind == TY_FLT) && !IsIndexOpt(dt)) {
        fitfail = OptIndexWhy(fitnode, t);
        return false;
    }
    switch (dt->kind) {
        case TY_INT:
            if (t->kind != TY_INT) return false;
            // An index or bound type takes only a value of one of the same
            // array (an index where a bound is wanted), at most as wide: no
            // constant, and no computed value, says anything about the
            // array's length (§3.11).
            if (dt->ix) {
                if (IndexFits(t, dt)) {
                    v.someindex = IsIndexOpt(dt) && (v.someindex || !IsIndexOpt(t));
                    v.type = dt;
                    return true;
                }
                fitfail = cat("expected a value of type ", TypeStr(dt), ", got ", TypeStr(t),
                              v.ck == CK_INT || v.litint ? " constant" : "",
                              " (only `x as ", TypeStr(dt), "` makes one, checking x against ",
                              dt->ix->arr->name, ".len, §3.11)");
                return false;
            }
            // A literal parameter adapts to any integer type; whether the
            // literal fits is each call site's question (§7.7).
            if (v.unsized) {
                RecordLitAdapt(v, dt, fitnode ? fitnode->line : Line {});
                v.type = dt;
                return true;
            }
            if (v.flexint && dt->intstorage != IS_VARINT) {
                if (FlexFits(v, dt->intstorage)) {
                    v.type = dt;
                    return true;
                }
                fitfail = ConstsNoFit(v, dt);
                return false;
            }
            // A constant adapts to any integer type its value fits, and a
            // construct of constants to any type they all fit (§6.4).
            if (v.ck == CK_INT || (v.litint && dt->intstorage != IS_VARINT)) {
                if (v.litint ? ConstsFit(v, dt->intstorage)
                             : FitsIntStorage(v.ival, v.uns, dt->intstorage)) {
                    v.type = dt;
                    return true;
                }
                fitfail = ConstsNoFit(v, dt);
                return false;
            }
            if (dt->intstorage == IS_VARINT) {
                // varint stores hold the full i64 value range: every
                // integer type embeds except u64 (§3.6).
                if (t->intstorage != IS_U64 && t->intstorage != IS_VARINT) {
                    v.type = dt;
                    return true;
                }
                return false;
            }
            if (ImplicitInt(t->intstorage, dt->intstorage)) {
                v.type = dt;
                return true;
            }
            return false;
        case TY_FLT:
            // Every integer converts to either float type (§6.3).
            if (t->kind == TY_INT) {
                IntToFloat(v, dt);
                return true;
            }
            if (t->kind != TY_FLT) return false;
            // A float taking its type from its literals adapts to f32; f32
            // widens to f64.
            if (IsF32(dt)) { if (!LitFloat(v)) return false; }
            else if (!IsF32(t)) return false;
            if (v.unsized) RecordLitAdapt(v, dt, fitnode ? fitnode->line : Line {});
            v.type = dt;
            return true;
        case TY_ARRAY: {
            // Construction of an array from another array/slice of the
            // same element type (copies, §3.7/§4.2). Fixed destinations
            // need a statically known length, so only [] adapts.
            TypeExpr *selem = nullptr;
            if (t->kind == TY_ARRAY) selem = t->arr->sub;
            else if (t->kind == TY_SLICE) selem = t->sub;
            else return false;
            if (v.emptyarr) {
                if (dt->arr->akind == A_FIXED && ArraySize(dt->arr) != 0) return false;
                v.type = dt;
                return true;
            }
            if (dt->arr->akind == A_FIXED) return false;
            if (!TypeEq(selem, dt->arr->sub)) return false;
            if (t->kind == TY_SLICE && HoldsLinear(selem)) {
                fitfail = cat("constructing ", TypeStr(dt), " from a slice copies elements, "
                              "and a ", TypeStr(selem), " holds a linear value: keep the slice "
                              "to borrow the elements, or move each one with pop and push");
                return false;
            }
            v.type = dt;
            return true;
        }
        case TY_SLICE:
            // The same slice type but for constness: adding `const` is
            // implicit, and dropping it was rejected above for a slot and
            // is the read-only instantiation everywhere else (§9.5).
            if (t->kind == TY_SLICE && TypeEq(t->sub, dt->sub)) {
                v.type = dt;
                return true;
            }
            return false;
        case TY_REF: {
            if (t->kind != TY_REF) return false;
            if (!TypeEq(t->ref->sub, dt->ref->sub)) return false;
            if (t->ref->lenstorage >= 0) return false;  // Values are never relative.
            if (dt->ref->lenstorage >= 0) {
                // Storing an ordinary reference into a relative reference
                // location (§3.9). A self-relative one needs both ends in
                // the same root array; an `in pool` one needs the value in
                // the pool, and takes the destination wherever it is.
                if (t->ref->optional && !dt->ref->optional) return false;
                // Null stores as the sentinel offset, which means the same
                // in every location, so an optional relative slot takes a
                // null wherever the slot is: a linked structure's sentinel
                // end does not force plain links. A null has no roots
                // (NullLit, RefProvOf), or static data exactly
                // (default<T>(), a parameter given one), where nothing else
                // a writable reference is given points (§9.5), nor one to a
                // type no literal supplies; a read-only u8 one may point
                // into a string literal. As one alternative of a merged
                // value it names no array (§9.2): the others say where the
                // value points.
                auto nullalt = [&](const RootAlt &a) {
                    return !a.root && a.exact && t->ref->optional &&
                           (v.writable || !StaticCanContain(t->ref->sub));
                };
                Roots links;
                for (auto &a : v.alts) if (!nullalt(a)) links.Add(a);
                // A reference that points nowhere yet (RefProvOf), or a
                // location reached through one, is read again once it does.
                if (links.None() || (!dt->ref->pool && curdst.unknown)) {
                    v.type = dt;
                    return true;
                }
                // The target must be the *same* array, so a root that only
                // bounds the pointee's lifetime will not do (§9.5).
                auto want = dt->ref->pool ? dt->ref->pool : curdst.roots.Root();
                auto have = dt->ref->pool ? PoolOf(links.Root()) : links.Root();
                auto fits = dt->ref->pool ? want && links.Exact() && have == want
                    : RelativeDestination(links, curdst, fitnode, recordingrelative);
                if (!fits) {
                    auto why = links.Exact() ? string() : ReadBackWhy(links);
                    auto vroot = links.Root() ? links.Root()->name : string_view("static data");
                    fitfail = cat(dt->ref->pool
                                      ? cat("a relative reference in ", want->name,
                                            " must point into ", want->name, " (§3.9); ")
                                      : string("a relative reference must point within the "
                                               "same root as its location (§3.9); "),
                                  !why.empty() ? why
                                  : !links.Exact()
                                      ? cat("this reference's root is not known exactly, "
                                            "only that it outlives ", vroot)
                                  : cat("this reference is rooted at ", vroot));
                    return false;
                }
                v.type = dt;
                return true;
            }
            // T& widens to T?.
            if (dt->ref->optional && !t->ref->optional) { v.type = dt; return true; }
            // The same reference type but for constness (as for slices).
            if (dt->ref->optional == t->ref->optional) { v.type = dt; return true; }
            return false;
        }
        case TY_ENUM: {
            // Mode adaptation copies at construction (fixed <-> variable);
            // a variant value constructs its enum (the tag is static).
            auto adt = AdtOf(t);
            if (!adt || !SameAdt(adt, dt)) return false;
            if (!dt->enu->varmode && !GetEnumInst(dt)->allfixed) return false;
            v.type = dt;
            return true;
        }
        default: return false;
    }
}

inline string TypeCheck::ConstStr(const Val &v) {
    return v.uns ? cat((uint64_t)v.ival) : cat(v.ival);
}

// A conjunct of a `requires` clause (§7.17), checked as the condition it is:
// a comparison of what the bounds analysis reads at every call (BCE::TermOf,
// BCE::LenTermOf), so that a caller that keeps to it can be shown to. Or one
// of the `ensures` clause of `promiser` (§7.18), which it reads at a return,
// and again after every call: what it names is then the same at both.
inline void TypeCheck::CheckRequirement(const Requirement *req, Node *cond,
                                        const FnSpec *promiser) {
    auto refuse = [&](Node *n, string_view what) {
        dumpwritten = true;
        string text;
        n->Dump(text, 0);
        dumpwritten = false;
        if (text.starts_with("(") && text.ends_with(")")) text = text.substr(1, text.size() - 2);
        if (auto nl = text.find('\n'); nl != string::npos) text = cat(text.substr(0, nl), " …");
        Error(n, cat("fn ", req->sf->qname, "'s ", promiser ? "ensures" : "requires", " clause: `",
                     text, "` is ", what,
                     "; a clause is comparisons of integer variables, constants and array "
                     "lengths, joined by && ",
                     promiser ? "(§7.18)" : "(§7.17): assert any other condition in the body"));
    };
    auto arrays = [&](Node *n) {
        for (; !Is<Ident>(n); n = Is<Dot>(n)->obj)
            if (auto d = Is<Dot>(n); !d || !d->IsField()) return false;
        return true;
    };
    auto isresult = [&](const VarDef *v) {
        return promiser && find(promiser->results.begin(), promiser->results.end(), v) !=
                               promiser->results.end();
    };
    // Refuses n where a caller cannot name what it reads once the call has
    // returned: an integer variable, or the length of what `n` is.
    auto lasting = [&](Node *n, Node *read, string_view of) {
        if (!promiser) return;
        auto inner = n;
        while (auto d = Is<Dot>(inner)) inner = d->obj;
        auto v = Is<Ident>(inner)->vdef;
        if (!v) return;
        if (isresult(v) && inner != n) refuse(read, cat(of, "a field of a result"));
        if (!v->isparam || v->ownerspec != promiser) return;
        if (v->isvar)
            refuse(read, cat(of, "a var parameter, which its body may assign"));
        if (inner != n && v->type->kind != TY_REF)
            refuse(read, cat(of, "a field of a parameter passed by value, which is the body's own"));
        if (v->type->kind == TY_ARRAY && v->type->arr->akind != A_FIXED)
            refuse(read, cat(of, "an array passed by value, which is the body's own"));
    };
    function<void(Node *)> operand = [&](Node *n) {
        if (auto d = Is<Dot>(n)) {
            if (d->member == B_LEN) {
                if (!arrays(d->obj)) refuse(n, "not the length of a variable or a field of one");
                lasting(d->obj, n, "the length of ");
                return;
            }
            if (d->member == B_CAP) refuse(n, "a capacity");
        }
        if (!n->exprtype || n->exprtype->kind != TY_INT) refuse(n, "not an integer");
        if (Is<IntLit>(n)) return;
        if (auto id = Is<Ident>(n)) {
            if (id->vdef && id->vdef->type && id->vdef->type->kind == TY_REF)
                refuse(n, "read through a reference");
            lasting(n, n, "");
            return;
        }
        if (auto u = Is<Unary>(n); u && u->op == T_MINUS) return operand(u->child);
        if (auto ac = Is<AsCast>(n)) return operand(ac->child);
        if (auto b = Is<Binary>(n)) {
            switch (b->op) {
                case T_PLUS: case T_MINUS: case T_MUL: case T_DIV: case T_MOD:
                case T_BITAND: case T_SHL: case T_SHR:
                    operand(b->left);
                    operand(b->right);
                    return;
                default: break;
            }
        }
        refuse(n, Is<Dot>(n) ? "read out of a field" : Is<Index>(n) ? "read out of an element"
                  : Is<Call>(n) ? "the result of a call" : "not arithmetic the analysis follows");
    };
    auto b = Is<Binary>(cond);
    switch (b ? b->op : T_EOF) {
        case T_LT: case T_LTEQ: case T_GT: case T_GTEQ: case T_EQ: case T_NEQ:
            operand(b->left);
            operand(b->right);
            return;
        default: refuse(cond, "not a comparison");
    }
}

// Conditions: bool, or an optional (§3.8 truthiness + narrowing). Plain
// references decay (a bool& condition reads its pointee); an already
// narrowed optional stays a valid (trivially true) test.
inline Val TypeCheck::CheckCond(Node *&n) {
    DestScope ds(*this, Dest {});
    FlagScope rs(inreturn, false);
    auto v = CheckV(n, nullptr);
    // The test reads what a reference names, as an operand would.
    if (IsIntT(DecayedType(v))) n->exprtype = DecayedType(v);
    if (TestOptIndex(n, v)) {
        v = Val {};
        v.type = ast.booltype;
        return v;
    }
    auto id = Is<Ident>(n);
    auto narrowedopt = id && id->vdef && IsOptional(id->vdef->type) && id->vdef->narrowed;
    if (!narrowedopt) v = DecayRef(v);
    n->exprtype = v.type;
    if (!narrowedopt && v.type->kind != TY_BOOL && !IsOptional(v.type))
        Error(n, cat("condition must be bool or an optional, got ", TypeStr(v.type)));
    return v;
}

// Unifies two branch values (literal/f32/root adaptations); null = branch
// diverged (bottom). Errors when both produce values of unrelated types
// and a value is wanted.
inline TypeExpr *TypeCheck::UnifyBranch(TypeExpr *a, TypeExpr *b, Node *at, bool wantvalue) {
    if (!a) return b;
    if (!b) return a;
    if (TypeEq(a, b)) return a;
    if (TopConstEq(a, b)) return a->cq ? a : b;   // Read-only in one branch: in both.
    if (IsIndexOpt(a) || IsIndexOpt(b)) {
        if (IndexFits(a, b)) return b;
        if (IndexFits(b, a)) return a;
        if (!wantvalue) return ast.voidtype;
        Error(at, cat("branches have mismatched types: ", TypeStr(a), " vs ", TypeStr(b)));
    }
    if (a->kind == TY_INT && b->kind == TY_INT && (a->ix || b->ix)) {
        // Index or bound types of one array join at the wider width, as a
        // bound if either is one; anything else joins as the plain
        // integers they are (§3.11).
        if (a->ix && b->ix && a->ix->arr == b->ix->arr) {
            auto upto = a->ix->upto || b->ix->upto;
            if (ImplicitInt(a->intstorage, b->intstorage))
                return ast.IndexTypeOf(b->intstorage, b->ix->arr, upto, at->line);
            if (ImplicitInt(b->intstorage, a->intstorage))
                return ast.IndexTypeOf(a->intstorage, a->ix->arr, upto, at->line);
        }
        return UnifyBranch(ast.NoIndex(a), ast.NoIndex(b), at, wantvalue);
    }
    if (a->kind == TY_INT && b->kind == TY_INT) {
        if (ImplicitInt(a->intstorage, b->intstorage)) return b;
        if (ImplicitInt(b->intstorage, a->intstorage)) return a;
    }
    if (a->kind == TY_FLT && b->kind == TY_FLT) return ast.flttypes[FS_F64];
    // An integer branch converts to the other's float type (§6.3).
    if (a->kind == TY_INT && b->kind == TY_FLT) return b;
    if (a->kind == TY_FLT && b->kind == TY_INT) return a;
    if (!wantvalue) return ast.voidtype;
    Error(at, cat("branches have mismatched types: ", TypeStr(a), " vs ", TypeStr(b)));
}

inline Val TypeCheck::VoidVal() {
    Val v;
    v.type = ast.voidtype;
    return v;
}

// &lvalue: reference creation (§3.8) with its restrictions. On a location
// that itself holds a reference (a reference variable or field), yields
// the stored reference — there are no references to references.
inline Val TypeCheck::CheckRefOf(Unary *x) {
    DestScope ds(*this, Dest {});
    auto lv = CheckLValue(x->child);
    if (lv.var) RequireAssigned(lv.var, x);
    // A resizable value has a header of its own only as a whole variable or
    // as a frame object's tail (C.2).
    if (!lv.var && !lv.fotail && lv.type->kind != TY_REF &&
        ClassOf(lv.type) == SC_RESIZABLE)
        NoResizableRef(x);
    if (lv.type->kind == TY_REF) {
        // Out of a container, the stored reference is a read-back (§9.5).
        if (!lv.var) return ContainerRead(lv);
        Val v;
        v.type = LoadType(lv.type);  // Relative refs load as plain (§3.9).
        v.SetProv(RefProvOf(lv.var));
        return v;
    }
    Val v;
    v.type = ast.RefTo(ast.PlainOf(lv.type), x->line);
    v.SetProv(lv);
    // A field or an element of a const type is as read-only through a
    // reference as a variable of one (§9.5); a slice's qualifier is about
    // its elements, not the slot the reference names.
    v.writable = x->writes && lv.writable && !lv.isvarint &&
                 (lv.type->kind == TY_SLICE || !lv.type->cq);
    // Where the variable is out of sight -- behind a parameter's class, or
    // read back -- a load through the reference has only its writability to
    // go by (SlotView): a slice variable's is no more than its binding's, as
    // when it is bound by reference (AutoRef), whatever its type says.
    if (lv.var && lv.type->kind == TY_SLICE)
        v.writable = v.writable && RefProvOf(lv.var).writable;
    v.type->cq = !v.writable;   // `&x` of a const value is a `const T&` (§9.5).
    v.basevar = lv.basevar;
    if (v.writable && x->writes) NoteWrite(v, lv.basevar);
    if (lv.var && v.writable && x->writes) NoteWritableRef(lv.var, x);
    if (auto sv = SliceVarOf(lv.var)) sv->slotref = true;
    return v;
}

// A writable reference to d is made at `at` (§4.1: `&d`, or d bound by
// reference). A `let` is written through one as a `var` is (§4.4), before
// or after anything that relies on its value: the marks this, RelyOnNonneg,
// ResizesToMark, RelyOnConstant and RelyOnExtent leave do not follow the
// flow, so neither a loop's later pass, a cycle's later round nor a nested
// function checked only once can get past them, and whichever comes second
// is an error (but for a resize, which is merely unbalanced after the
// reference).
inline void TypeCheck::NoteWritableRef(VarDef *d, Node *at) {
    if (!d->refwrite) d->refwrite = at;
    if (d->narrowuse)
        Error(at, cat(d->name, " is bound to a writable reference here, through which it may "
                      "become null, while its use at ", Where(d->narrowuse->line), " relies on "
                      "the test that showed it is not (§3.11); bind the reference to a copy of "
                      "it, or test a copy"));
    if (d->nonneguse)
        Error(at, cat(d->name, " is bound to a writable reference here, through which it may "
                      "become negative, while the comparison with a u64 at ",
                      Where(d->nonneguse->line), " relies on its value being non-negative "
                      "(§4.4, §6.1); convert the signed side with `as` there"));
    if (d->markuse)
        Error(at, cat(d->name, " is bound to a writable reference here, through which it may "
                      "change, while the resize at ", Where(d->markuse->line), " relies on it "
                      "still holding the length it was bound to (§4.4, §5.2); bind the "
                      "reference to a copy of it, or make ", d->name, " a var"));
    if (d->constuse)
        Error(at, cat(d->name, " is bound to a writable reference here, through which it may "
                      "change, while the ", d->constwhat, " at ", Where(d->constuse->line),
                      " relies on it keeping its initializer's value, as a named constant "
                      "(§4.4, §11.1); bind the reference to a copy of it, or declare ",
                      d->name, " const"));
    if (d->extentuse && !TypeFixesExtent(d, d->extentcap)) {
        auto what = d->extentcap ? "capacity" : "length";
        Error(at, cat(d->name, " is bound to a writable reference here, through which its ",
                      what, " may change, while the ", d->extentwhat, " at ",
                      Where(d->extentuse->line), " relies on it keeping its initializer's "
                      "(§3.3, §4.4, §11.1); bind the reference to a copy of it, or give ",
                      d->name, " a type that fixes its ", what));
    }
}

// A comparison with a u64 at `at` relies on v being non-negative (§6.1),
// and so on the `let`s it was read from keeping their initializers'
// values. Returns one bound to a writable reference (NoteWritableRef),
// which may not have.
inline VarDef *TypeCheck::RelyOnNonneg(const Val &v, Node *at) {
    for (auto d = v.nonnegfrom; d; d = d->nonnegfrom) {
        if (d->refwrite) return d;
        if (!d->nonneguse) d->nonneguse = at;
    }
    return nullptr;
}

// A compile-time size, fill count or match pattern takes the named constant
// d at its initializer's value (§11.1), directly or through the initializer
// of the one it names, so relies on d keeping that value, which a writable
// reference to d could change (§4.4). As with a comparison relying on a
// `let` (RelyOnNonneg), whichever comes second is an error.
inline void TypeCheck::RelyOnConstant(ConstUse &use, VarDef *d) {
    if (d->refwrite)
        Error(use.at, cat("the ", use.what, " relies on ", use.named->name,
                          " keeping its initializer's value",
                          d != use.named ? cat(", which rests on ", d->name, "'s") : string(),
                          ", but a writable reference bound to ", d->name, " at ",
                          Where(d->refwrite->line), " may change it (§4.4, §11.1); bind that "
                          "reference to a copy of it, or declare ", d->name, " const"));
    if (!d->constuse) {
        d->constuse = use.at;
        d->constwhat = use.what;
    }
}

// A constant read from a named constant (Val::constfrom) adapts at `at` to
// a type other than its own, as a literal would (§3.1): that relies on the
// named constants it was computed from keeping their initializers' values.
// A trial relies on nothing.
inline void TypeCheck::RelyOnNamed(const Val &v, Node *at) {
    if (unifytrial || !v.constfrom) return;
    ConstUse use { at, "use as a literal", v.constfrom };
    for (auto d = v.constfrom; d; d = d->constfrom) RelyOnConstant(use, d);
}

// Whether d's type fixes its length (`cap`: its capacity), which no
// assignment or reference can then change (§3.3). Not before d is checked.
inline bool TypeCheck::TypeFixesExtent(VarDef *d, bool cap) {
    auto t = d->type;
    if (!t || t->kind != TY_ARRAY) return false;
    return cap ? t->arr->akind == A_LIMITED && t->arr->sizeexpr : t->arr->akind == A_FIXED;
}

// A compile-time size, capacity or fill count takes the `.len` (`cap`: the
// `.cap`) the initializer of the global d gives (§3.3), directly or through
// the initializer of use.named. Where d's type fixes it, nothing can change
// it. Where it does not, as a string literal's `const u8[:]` does not, a
// `var` may be assigned another, and a `let` is relied on as a named
// constant is (RelyOnConstant), though no reference to one holding a
// literal's slice is writable (§9.5): whichever of the use and a writable
// reference to it comes second is an error (NoteWritableRef). A reference
// cannot come before d's declaration has been checked, naming d before its
// initializer runs being an error (§11.1), but the use can, while d's type
// is unknown: a `var`'s declaration checks it then (CheckVarExtent), and a
// writable reference to a `let` afterwards.
inline void TypeCheck::RelyOnExtent(ConstUse &use, VarDef *d, bool cap) {
    if (TypeFixesExtent(d, cap)) return;
    auto what = cap ? "capacity" : "length";
    auto rests = d != use.named ? cat(", which rests on ", d->name, "'s") : string();
    if (d->type && d->isvar)
        Error(use.at, cat("the ", use.what, " relies on ", use.named->name,
                          " keeping its initializer's ", what, rests, ", but ", d->name,
                          " is a var of type ", TypeStr(d->type), ", which does not fix it "
                          "(§3.3); declare ", d->name, " let, or give it a type that fixes "
                          "its ", what));
    if (d->refwrite)
        Error(use.at, cat("the ", use.what, " relies on ", use.named->name,
                          " keeping its initializer's ", what, rests,
                          ", but a writable reference bound to ", d->name, " at ",
                          Where(d->refwrite->line), " may change it (§3.3, §4.4, §11.1); bind "
                          "that reference to a copy of it, or give ", d->name, " a type that "
                          "fixes its ", what));
    if (!d->extentuse) {
        d->extentuse = use.at;
        d->extentwhat = use.what;
        d->extentcap = cap;
    }
}

// The var global d's declaration, at `at`, has given it its type, after a
// size took the `.len` or `.cap` its initializer gives (RelyOnExtent), which
// the type must fix, since an assignment may give d another.
inline void TypeCheck::CheckVarExtent(VarDef *d, Node *at) {
    if (!d->isvar || !d->extentuse || TypeFixesExtent(d, d->extentcap)) return;
    auto what = d->extentcap ? "capacity" : "length";
    Error(at, cat(d->name, " is a var of type ", TypeStr(d->type), ", which does not fix its ",
                  what, ", while the ", d->extentwhat, " at ", Where(d->extentuse->line),
                  " relies on it keeping its initializer's (§3.3); declare ", d->name,
                  " let, or give it a type that fixes its ", what));
}

// Folds a constant binary op at the width and signedness of out.type
// (FoldIntOp, ast.h, which the optimizer folds with too). Operand values fit
// out.type (the unify rules ensured it). A zero divisor aborts at run time,
// which a constant expression need not wait for; one a named constant gives
// is left to run time, as a division naming it is in a `for` count (§6.5).
inline void TypeCheck::FoldInt(TType op, Val &l, Val &r, Val &out, Node *at) {
    if (l.ck != CK_INT || r.ck != CK_INT) return;
    auto s = out.type->intstorage;
    if (s == IS_VARINT) return;
    if ((op == T_DIV || op == T_MOD) && !r.ival) {
        if (r.constfrom) return;
        Error(at, "constant division by zero");
    }
    int64_t res;
    if (!FoldIntOp(op, l.ival, r.ival, s, res)) return;
    out.ck = CK_INT;
    out.ival = res;
    out.uns = s == IS_U64 && res < 0;
    // One chain carries on; the other operand's named constants are relied
    // on here.
    if (l.constfrom && r.constfrom) RelyOnNamed(r, at);
    out.constfrom = l.constfrom ? l.constfrom : r.constfrom;
}

// The operand/result type of a binary numeric operator: equal types
// stand; a constant adapts to the other operand's type; otherwise the
// operand that implicitly widens into the other picks the wider type
// (§6.1). Returns null for non-numeric pairs, and where a trial finds no
// common type (unifytrial).
inline TypeExpr *TypeCheck::UnifyNumeric(Node *at, TType op, Val &lv, Val &rv, TypeExpr *lt,
                                         TypeExpr *rt, bool cmp) {
    auto fail = [&](const string &msg) -> TypeExpr * {
        if (!unifytrial) Error(at, msg);
        return nullptr;
    };
    if (IsIntT(lt) && IsIntT(rt)) {
        if (TypeEq(lt, rt)) return lt;
        // A construct of integer constants (Val::litint) adapts as the
        // constants would.
        auto lconst = lv.ck == CK_INT || lv.litint || lv.flexint,
             rconst = rv.ck == CK_INT || rv.litint || rv.flexint;
        // A literal parameter adapts to a typed operand, as a constant
        // does; meeting a constant, it stays at its own type (§7.7).
        if (lv.unsized && !rv.unsized && !rconst) {
            RecordLitAdapt(lv, rt, at->line);
            return rt;
        }
        if (rv.unsized && !lv.unsized && !lconst) {
            RecordLitAdapt(rv, lt, at->line);
            return lt;
        }
        if (lconst && rconst) {
            if (lv.uns || rv.uns) {
                auto neg = [](const Val &x) {
                    return (x.litint || x.flexint) ? x.litlo < 0 : !x.uns && x.ival < 0;
                };
                if (neg(lv) || neg(rv))
                    return fail("constant operands have no common type (one is above "
                                "i64.max, the other negative)");
                return ast.inttypes[IS_U64];
            }
            return ast.inttypes[IS_I64];
        }
        auto fits = [&](const Val &c, TypeExpr *t) {
            return c.flexint || c.notconst ? FlexFits(c, t->intstorage)
                   : c.litint ? ConstsFit(c, t->intstorage)
                              : FitsIntStorage(c.ival, c.uns, t->intstorage);
        };
        if (lconst) {
            if (!fits(lv, rt)) return fail(ConstsNoFit(lv, rt));
            RelyOnNamed(lv, at);
            return rt;
        }
        if (rconst) {
            if (!fits(rv, lt)) return fail(ConstsNoFit(rv, lt));
            RelyOnNamed(rv, at);
            return lt;
        }
        if (ImplicitInt(lt->intstorage, rt->intstorage)) return rt;
        if (ImplicitInt(rt->intstorage, lt->intstorage)) return lt;
        // §6.1: a comparison produces bool, so it has no result type to
        // pick and the mathematical answer across signedness is never in
        // doubt. u64 is the one unsigned type with no signed supertype;
        // it may meet a signed operand the compiler knows is
        // non-negative, and the compare is then a single unsigned one.
        // Without that knowledge the conversion could change the value,
        // so the cast has to be written (and thought about).
        if (cmp) {
            auto isu64 = [](TypeExpr *t) { return t->intstorage == IS_U64; };
            if (isu64(lt) != isu64(rt)) {
                auto &sv = isu64(lt) ? rv : lv;
                auto st = isu64(lt) ? rt : lt;
                if (!IsUnsigned(st->intstorage)) {
                    if (sv.nonneg) {
                        // A trial relies on nothing: where a writable reference may
                        // make the signed side negative, it finds no common type.
                        if (unifytrial) {
                            for (auto d = sv.nonnegfrom; d; d = d->nonnegfrom)
                                if (d->refwrite) return nullptr;
                            return ast.inttypes[IS_U64];
                        }
                        if (auto w = RelyOnNonneg(sv, at)) {
                            auto d = sv.nonnegfrom;
                            Error(at, cat("comparing ", TypeStr(lt), " with ", TypeStr(rt),
                                          " relies on ", d->name, " being non-negative",
                                          w != d ? cat(", which rests on ", w->name) : string(),
                                          ", but a writable reference bound to ", w->name,
                                          " at ", Where(w->refwrite->line), " may make it "
                                          "negative (§4.4, §6.1); convert it with `as`"));
                        }
                        return ast.inttypes[IS_U64];
                    }
                    return fail(cat("comparing ", TypeStr(lt), " with ", TypeStr(rt),
                                    " needs the signed side to be known non-negative "
                                    "(a literal, .len/.cap, or a `let` bound to one); "
                                    "convert it with `as` otherwise"));
                }
            }
        }
        return fail(cat("operands of ", TName(op), " have no common type: ", TypeStr(lt),
                        " and ", TypeStr(rt), " (convert one with `as`)"));
    }
    if (lt->kind == TY_FLT && rt->kind == TY_FLT) {
        if (TypeEq(lt, rt)) return lt;
        // One side is f32, the other f64: an f64 taking its type from its
        // literals adapts to the typed side, otherwise f32 widens (§6.3).
        auto &wide = IsF32(lt) ? rv : lv;
        auto narrow = IsF32(lt) ? lt : rt;
        if (LitFloat(wide)) {
            RecordLitAdapt(wide, narrow, at->line);
            RelyOnNamed(wide, at);
            return narrow;
        }
        return ast.flttypes[FS_F64];
    }
    // An integer operand converts to the float operand's type (§6.3).
    if (lt->kind == TY_FLT && IsIntT(rt)) return lt;
    if (IsIntT(lt) && rt->kind == TY_FLT) return rt;
    return nullptr;
}

// Re-types an operand to its numeric type ct: adapted constants and
// implicitly widened operands emit at ct downstream, an integer converts to
// a float ct in a node of its own, and a float of literals and integers is
// computed at ct throughout. Binary unification and scalar broadcasting use
// the same conversion.
inline void TypeCheck::RetypeOperand(Node *&n, Val &v, TypeExpr *ct) {
    if (auto t = LoadType(v.type); ct->kind == TY_FLT && IsIntT(t)) {
        ToFloat(n, t, ct);
    } else {
        if (v.litfloat && !TypeEq(v.type, ct)) RetypeFlex(n, ct);
        else if (v.flexint && !TypeEq(v.type, ct)) RetypeFlexInt(n, ct);
        else if (v.litint && !TypeEq(v.type, ct)) RetypeBranches(n, ct);
        n->exprtype = ct;
    }
    RetypeVal(v, ct);
}

inline void TypeCheck::RetypeOperands(Node *&left, Node *&right, Val &lv, Val &rv,
                                      TypeExpr *ct) {
    RetypeOperand(left, lv, ct);
    RetypeOperand(right, rv, ct);
}

// An operand's value as the unified type ct gives it (RetypeOperands).
inline void TypeCheck::RetypeVal(Val &v, TypeExpr *ct) {
    if (ct->kind == TY_FLT && IsIntT(LoadType(v.type))) IntToFloat(v, ct);
    else v.type = ct;
}

inline Val TypeCheck::CheckRefIdentity(Binary *b) {
    DestScope ds(*this, Dest {});
    // Reference identity (§4.5): the addresses, never the pointees. Each
    // side is a reference (plain or optional) or null, or storage taken
    // by reference as a `.=` binding takes it; the pointee types agree.
    auto lv = CheckV(b->left, nullptr);
    auto nooptindex = [&](const Val &v) {
        if (IsIndexOpt(v.type))
            Error(b, cat(TName(b->op), " compares references by address, and a ", TypeStr(v.type),
                         " is a value: compare it with ", b->op == T_DOTEQ ? "==" : "!=",
                         " (§3.11)"));
    };
    nooptindex(lv);
    if (lv.lvalue && !IsRefOrSlice(lv.type)) {
        b->left = AutoRef(b->left, lv, false);
        RecordVal(b->left, lv);
    }
    auto rv = CheckV(b->right, nullptr);
    nooptindex(rv);
    if (rv.lvalue && !IsRefOrSlice(rv.type))
        b->right = AutoRef(b->right, rv, false);
    b->left->exprtype = lv.type;
    b->right->exprtype = rv.type;
    auto isref = [&](const Val &v) { return v.isnull || v.type->kind == TY_REF; };
    if (!isref(lv) || !isref(rv))
        Error(b, cat(TName(b->op), " compares references by address; got ",
                     TypeStr(lv.type), " and ", TypeStr(rv.type)));
    if (!lv.isnull && !rv.isnull && !TypeEq(lv.type->ref->sub, rv.type->ref->sub))
        Error(b, cat(TName(b->op), " needs references to the same type, got ",
                     TypeStr(lv.type), " and ", TypeStr(rv.type)));
    Val v;
    v.type = ast.booltype;
    return v;
}

inline Val TypeCheck::CheckLogical(Binary *b) {
    CheckCond(b->left);
    auto snap = SaveFlow();
    NarrowCond(b->left, b->op == T_ANDAND);
    auto mid = SaveFlow();
    CheckCond(b->right);
    // The right operand may not run, and runs after the left test: what
    // it un-narrows is un-narrowed after the condition, and the left test
    // cannot narrow it for the region the condition guards; what it
    // assigns may be assigned after the condition.
    b->rightkills.clear();
    vector<VarDef *> mayassign;
    for (auto &e : mid.locals) {
        if (!InScope(e.var, e.index)) continue;
        auto v = e.var;
        if (e.state.narrowed && !v->narrowed) b->rightkills.push_back(v);
        if (v->maybeassigned) mayassign.push_back(v);
    }
    for (auto [gv, gn] : mid.globals)
        if (gn && !gv->narrowed) b->rightkills.push_back(gv);
    // What it leaves emptied may not be, but what it ended stays ended.
    auto rightkills = cur.kills;
    // Join the right operand's obligations with those on the short-circuit
    // path. In `h && release(h)`, for example, the skipped path knows h
    // is null. Reuse the snapshot's entries for the right-hand exit.
    if (!reachable) mid.lin.clear();
    for (auto &l : mid.lin) l.flow = l.var->lin;
    RestoreFlow(snap);
    if (!snap.lin.empty()) {
        NarrowCond(b->left, b->op == T_OROR, true);
        for (auto &l : mid.lin)
            if (InScope(l.var, l.index)) l.var->lin = JoinLinear(l.var->lin, l.flow);
        LinearAgree(b, "condition");
    }
    erase_if(cur.kills, [&](const Kill &k) {
        return none_of(rightkills.begin(), rightkills.end(), [&](const Kill &l) {
            return l.container == k.container && l.base == k.base && l.path == k.path;
        });
    });
    for (auto kv : b->rightkills) kv->narrowed = nullptr;
    for (auto v : mayassign) v->maybeassigned = true;
    Val v;
    v.type = ast.booltype;
    return v;
}

inline Val TypeCheck::CheckBinaryResult(Binary *b, Val &lv, Val &rv, const FlowMark *entry) {
    NoUntypedEmptyArray(lv, b->left, TName(b->op));
    NoUntypedEmptyArray(rv, b->right, TName(b->op));
    auto lt = LoadType(lv.type), rt = LoadType(rv.type);
    // An exemplar's opaque operand (CheckExemplars) supports any operator:
    // a comparison is a bool, anything else is of the opaque type.
    if (IsOpaque(lt) || IsOpaque(rt)) {
        Val v;
        auto compare = b->op == T_EQ || b->op == T_NEQ || b->op == T_LT || b->op == T_GT ||
                       b->op == T_LTEQ || b->op == T_GTEQ;
        v.type = compare ? ast.booltype : IsOpaque(lt) ? lt : rt;
        return v;
    }
    if (ClassOf(lt) == SC_ROOT || ClassOf(rt) == SC_ROOT)
        Error(b, "root owners do not support value operators; operate on their fields instead");
    auto numeric = [](TypeExpr *t) { return IsIntT(t) || t->kind == TY_FLT; };
    if (b->op == T_EQ || b->op == T_NEQ) {
        Val v;
        v.type = ast.booltype;
        // null tests: the other side must be an optional (an already
        // narrowed optional variable still counts).
        if (lv.isnull || rv.isnull) {
            auto othernode = lv.isnull ? b->right : b->left;
            auto &other = lv.isnull ? rt : lt;
            auto oid = Is<Ident>(othernode);
            auto narrowedopt = oid && oid->vdef &&
                               (IsOptional(oid->vdef->type) || IsIndexOpt(oid->vdef->type));
            if (!IsOptional(other) && !IsIndexOpt(other) && !narrowedopt &&
                !(lv.isnull && rv.isnull))
                Error(b, cat("only optionals compare against null, not ",
                             TypeStr(other)));
            // Lane comparisons use the operands' values directly, so the
            // null must have its index width and all-ones representation, and
            // one a construct or a block gives the type it is compared as.
            auto t = LoadType(narrowedopt ? oid->vdef->type : other);
            auto null = lv.isnull ? b->left : b->right;
            if (IsIndexOpt(t) || !Is<NullLit>(null)) {
                null->exprtype = t;
                RetypeBranches(null, t);
            }
            return v;
        }
        // An optional index equals an index of its array, or another
        // optional one: null equals only null (§3.11).
        if (IsIndexOpt(lt) || IsIndexOpt(rt)) {
            auto l = LoadType(b->left->exprtype), r = LoadType(b->right->exprtype);
            if (!IsIndexT(l) || !IsIndexT(r) || l->ix->arr != r->ix->arr ||
                l->ix->upto || r->ix->upto ||
                (l->ix->opt && r->ix->opt && l->intstorage != r->intstorage))
                Error(b, cat("cannot compare ", TypeStr(l), " with ", TypeStr(r),
                             ": an optional index equals only null, or an index of the same "
                             "array (§3.11)"));
            // Comparison runs at the operands' common width. Even a wider
            // index of this array cannot equal the optional's null.
            if (l->intstorage != r->intstorage)
                RetypeOperands(b->left, b->right, lv, rv,
                               ast.NoIndex(ImplicitInt(l->intstorage, r->intstorage) ? r : l));
            return v;
        }
        if (!numeric(lt) || !numeric(rt)) {
            if (lt->kind == TY_FN || lt->kind == TY_VOID)
                Error(b, "these values cannot be compared");
            if ((lt->kind == TY_ENUM && rt->kind == TY_VARIANT) ||
                (lt->kind == TY_VARIANT && rt->kind == TY_ENUM)) {
                auto target = lt->kind == TY_ENUM ? lt : rt;
                auto variant = lt->kind == TY_VARIANT ? lt : rt;
                if (SameAdt(AdtOf(variant), target)) {
                    if (ClassOf(target) == SC_RESIZABLE)
                        Error(b, "resizable enums cannot be compared");
                    auto n = lt->kind == TY_VARIANT ? b->left : b->right;
                    NoRelRefCopy(n, variant);
                    if (lt->kind == TY_ENUM) NoRelRefTempRead(b->left, lv);
                    else NoRelRefTempRead(b->right, rv);
                    return v;
                }
            }
            // Two arrays or slices of one element type compare as slices,
            // whatever their kinds (§4.5): `name == "x"`, `a[..] == b`.
            auto elemof = [](TypeExpr *t) -> TypeExpr * {
                if (t->kind == TY_SLICE) return t->sub;
                if (t->kind == TY_ARRAY) return t->arr->sub;
                return nullptr;
            };
            if (!TypeEq(lt, rt) && elemof(lt) && elemof(rt) &&
                TypeEq(elemof(lt), elemof(rt))) {
                auto wrapleft = lt->kind != TY_SLICE;
                if (wrapleft) b->left = WholeSlice(b->left);
                if (rt->kind != TY_SLICE) b->right = WholeSlice(b->right);
                // The adaptation can turn a copied fixed-array operand into
                // a retained view. Recheck the RHS with that view live, as
                // call arguments are rechecked after parameter adaptation:
                // both operands from where the first began, where either
                // may have done anything to the flow (Binary::Check).
                if (entry) RewindFlow(*entry);
                if (wrapleft || entry) {
                    lv = Operand(b->left);
                    lt = LoadType(lv.type);
                }
                rv = Operand(b->right);
                rt = LoadType(rv.type);
            }
            if (!TopConstEq(lt, rt))
                Error(b, cat("== requires operands of the same type, got ",
                             TypeStr(lt), " and ", TypeStr(rt)));
            // Structural equality reads self-relative fields to compare their targets (§4.5).
            NoRelRefTempRead(b->left, lv);
            NoRelRefTempRead(b->right, rv);
            return v;
        }
    }
    if ((b->op == T_PLUS || b->op == T_MINUS || b->op == T_MUL || b->op == T_DIV || b->op == T_MOD) &&
        (!numeric(lt) || !numeric(rt))) {
        // Elementwise math on identical struct / fixed array types whose
        // scalar leaves are uniformly int or float (§6.1).
        if (TypeEq(lt, rt) && ElementwiseOK(lt)) {
            Val v;
            v.type = lt;
            v.Set(TempRoot(), false);
            return v;
        }
        if ((b->op == T_MUL || b->op == T_DIV) && numeric(lt) != numeric(rt)) {
            auto aggregate = numeric(lt) ? rt : lt;
            if (auto scalar = ElementwiseScalarType(aggregate)) {
                auto &sn = numeric(lt) ? b->left : b->right;
                auto &sv = numeric(lt) ? lv : rv;
                auto fitted = sv;
                MustFit(fitted, sn, scalar);
                RetypeOperand(sn, sv, scalar);
                Val v;
                v.type = aggregate;
                v.Set(TempRoot(), false);
                return v;
            }
        }
        Error(b, cat("operator ", TName(b->op), " cannot be applied to ",
                     TypeStr(lt), " and ", TypeStr(rt)));
    }
    // The operands' nodes as checked, before retyping may wrap them.
    auto l = b->left, r = b->right;
    TypeExpr *ct = nullptr;
    auto v = NumericBinary(b, lv, rv, ct, false);
    JudgeBinaryCasts(b, l, r, lv, rv, v, ct);
    return v;
}

// An ordering comparison of an integer with a constant that the integer's
// type alone decides, `u < 0` of an unsigned `u` or `b <= 255` of a u8, is a
// warning: it is always true or always false, which is rarely what was
// meant. Generic code is not judged, since another specialization's type
// may make the comparison matter (as for redundant casts, §6.3).
inline void TypeCheck::DecidedComparison(Binary *b, const Val &lv, const Val &rv, TypeExpr *lt,
                                         TypeExpr *rt) {
    auto isk = [](const Val &v) { return v.ck == CK_INT && !v.uns && !v.unsized; };
    if (isk(lv) == isk(rv) || InGenericCode()) return;
    // As `x op k`, the constant on the right.
    auto op = b->op;
    if (isk(lv)) op = op == T_LT ? T_GT : op == T_GT ? T_LT : op == T_LTEQ ? T_GTEQ : T_LTEQ;
    auto xt = isk(lv) ? rt : lt;
    auto k = isk(lv) ? lv.ival : rv.ival;
    if (!xt || !IsIntT(xt)) return;
    auto [lo, hi] = IntRange(xt->intstorage);
    // A u64 reaches beyond i64, which its range here stops at.
    auto hiknown = xt->intstorage != IS_U64;
    int r = -1;   // -1 undecided, else the comparison's value.
    switch (op) {
        case T_LT:   r = lo >= k ? 0 : hiknown && hi < k ? 1 : -1; break;
        case T_LTEQ: r = lo > k ? 0 : hiknown && hi <= k ? 1 : -1; break;
        case T_GT:   r = lo > k ? 1 : hiknown && hi <= k ? 0 : -1; break;
        case T_GTEQ: r = lo >= k ? 1 : hiknown && hi < k ? 0 : -1; break;
        default: break;
    }
    if (r < 0) return;
    Warn(b, cat("comparison is always ", r ? "true" : "false", ": ", TypeStr(xt), " values are ",
                hiknown ? cat(lo, " to ", hi) : cat(lo, " or more")));
}

// The value of the numeric operation b, `lv op rv` (§6.1, §6.2): the
// operands' common type `ct`, which their nodes take, and the result's type
// and constant. A `trial` changes no node and reports no error: it gives a
// value of no type where b would be one.
inline Val TypeCheck::NumericBinary(Binary *b, Val lv, Val rv, TypeExpr *&ct, bool trial) {
    auto op = b->op;
    auto lt = LoadType(lv.type), rt = LoadType(rv.type);
    FlagScope ut(unifytrial, unifytrial || trial);
    FlagScope lr(litrecord, litrecord && !trial);
    ct = nullptr;
    auto fail = [&](const string &msg) {
        if (!trial) Error(b, msg);
        return Val {};
    };
    auto retype = [&]() {
        if (trial) {
            RetypeVal(lv, ct);
            RetypeVal(rv, ct);
        } else {
            RetypeOperands(b->left, b->right, lv, rv, ct);
        }
    };
    // A constant division by zero is FoldInt's error.
    auto fold = [&](Val &v) {
        if (trial && lv.ck == CK_INT && rv.ck == CK_INT && (op == T_DIV || op == T_MOD) &&
            !rv.ival && !rv.constfrom)
            return false;
        FoldInt(op, lv, rv, v, b);
        return true;
    };
    // A shift of a constant by a count that is no constant, and integer
    // operations whose operands are constants, constructs of constants
    // (Val::litint) and such values, are no constants that adapt
    // (Val::flexint).
    auto flexint = [&](Val &v, bool shift) {
        int64_t llo, lhi, rlo, rhi;
        if (v.ck == CK_INT || !FlexConsts(lv, llo, lhi)) return;
        if (shift) {
            v.flexint = true;
            v.litlo = llo;
            v.lithi = lhi;
        } else if ((lv.flexint || rv.flexint || lv.litint || rv.litint) &&
                   FlexConsts(rv, rlo, rhi)) {
            v.flexint = true;
            v.litlo = std::min(llo, rlo);
            v.lithi = std::max(lhi, rhi);
        }
        if (!trial) b->flexint = v.flexint;
    };
    Val v;
    switch (op) {
        case T_LT: case T_GT: case T_LTEQ: case T_GTEQ:
            ct = UnifyNumeric(b, op, lv, rv, lt, rt, true);
            if (!ct)
                return fail(cat("ordering comparison requires numeric operands, got ",
                                TypeStr(lt), " and ", TypeStr(rt)));
            retype();
            if (!trial) DecidedComparison(b, lv, rv, lt, rt);
            v.type = ast.booltype;
            return v;
        case T_EQ: case T_NEQ:
            ct = UnifyNumeric(b, op, lv, rv, lt, rt, true);
            if (!ct) return Val {};
            retype();
            v.type = ast.booltype;
            return v;
        case T_SHL: case T_SHR:
            // Shifts: the left operand's type is the result type; the count
            // may be any integer type and is masked to the width (§6.2).
            if (!IsIntT(lt) || !IsIntT(rt))
                return fail(cat("shift requires integer operands, got ", TypeStr(lt), " and ",
                                TypeStr(rt)));
            ct = v.type = lv.ck == CK_INT ? ast.inttypes[lv.uns ? IS_U64 : IS_I64] : lt;
            if (!trial) b->left->exprtype = v.type;
            lv.type = v.type;
            if (!fold(v)) return Val {};
            flexint(v, true);
            return v;
        case T_BITAND: case T_BITOR: case T_XOR:
            if (!IsIntT(lt) || !IsIntT(rt))
                return fail(cat("bitwise operator requires integer operands, got ", TypeStr(lt),
                                " and ", TypeStr(rt)));
            ct = UnifyNumeric(b, op, lv, rv, lt, rt);
            if (!ct) return Val {};
            retype();
            v.type = ct;
            if (!fold(v)) return Val {};
            flexint(v, false);
            return v;
        case T_PLUS: case T_MINUS: case T_MUL: case T_DIV: case T_MOD: {
            ct = UnifyNumeric(b, op, lv, rv, lt, rt);
            if (!ct) return Val {};
            // Where no operand has a float type of its own, the result
            // takes the type its destination or other operand has, as a
            // float literal does (Val::litfloat).
            auto literal = [&](const Val &x, TypeExpr *t) { return IsIntT(t) || LitFloat(x); };
            auto flex = ct->kind == TY_FLT && literal(lv, lt) && literal(rv, rt);
            retype();
            v.type = ct;
            if (ct->kind == TY_INT) {
                if (!fold(v)) return Val {};
                flexint(v, false);
            } else if (lv.ck == CK_FLT && rv.ck == CK_FLT && op != T_MOD) {
                // % (fmod) is left to the runtime.
                auto x = lv.fval, y = rv.fval;
                if (IsF32(ct)) { x = (float)x; y = (float)y; }
                v.ck = CK_FLT;
                switch (op) {
                    case T_PLUS:  v.fval = x + y; break;
                    case T_MINUS: v.fval = x - y; break;
                    case T_MUL:   v.fval = x * y; break;
                    default:      v.fval = x / y; break;
                }
                if (IsF32(ct)) v.fval = (double)(float)v.fval;
            }
            v.litfloat = flex && v.ck != CK_FLT;
            if (!trial) b->litfloat = v.litfloat;
            if (flex) {
                // One chain carries on, as FoldInt's does.
                if (lv.constfrom && rv.constfrom) RelyOnNamed(rv, b);
                v.constfrom = lv.constfrom ? lv.constfrom : rv.constfrom;
            }
            return v;
        }
        default:
            assert(false);
            return Val {};
    }
}

// The value of the unary operation u, `-v` or `~v` (§6.2), as NumericBinary's
// is of a binary one: a trial changes no node, reports no error, and gives a
// value of no type where u would be one.
inline Val TypeCheck::NumericUnary(Unary *u, const Val &cv, bool trial) {
    auto v = cv;
    if (v.notconst && u->op == T_MINUS) {
        v.flexint = v.notconst = false;
        v.ck = CK_INT;
        v.ival = ~v.litlo;
    }
    auto t = LoadType(v.type);
    auto fail = [&](const string &msg) {
        if (!trial) Error(u, msg);
        return Val {};
    };
    Val r;
    switch (u->op) {
        case T_MINUS:
            if (IsIntT(t)) {
                // -(i64.min) leaves i64, so like a signed op that overflows
                // (FoldIntOp) it is no constant: a debug build aborts on it
                // at run time.
                if (v.ck == CK_INT && (v.uns || v.ival != INT64_MIN)) {
                    // -(2^63) is exactly i64.min; any other u64-range value
                    // cannot be negated.
                    if (v.uns && v.ival != INT64_MIN)
                        return fail("negated constant too large for i64");
                    r.type = ast.inttypes[IS_I64];
                    r.ck = CK_INT;
                    r.ival = v.uns ? INT64_MIN : -v.ival;
                    r.constfrom = v.constfrom;
                    if (!trial) {
                        // Keep 2^63 distinct from a signed i64.min, whose
                        // negation must still check for overflow.
                        if (v.uns) RelyOnNamed(v, u);
                        u->child->exprtype = v.uns ? ast.inttypes[IS_U64] : r.type;
                    }
                    return r;
                }
                if (IsUnsigned(t->intstorage))
                    return fail(cat("cannot negate a value of unsigned type ", TypeStr(t),
                                    " (convert with `as`)"));
                r.type = t;
            } else if (t->kind == TY_FLT) {
                r.type = t;
                if (v.ck == CK_FLT) {
                    r.ck = CK_FLT;
                    r.fval = -v.fval;
                } else {
                    r.litfloat = LitFloat(v);
                }
                r.constfrom = v.constfrom;
                if (!trial) u->litfloat = r.litfloat;
            } else if (ElementwiseOK(t)) {
                // Elementwise negation (§6.1): every leaf is a signed
                // integer, or every leaf a float.
                if (auto leaf = UnsignedLeaf(t))
                    return fail(cat("cannot negate a value of type ", TypeStr(t),
                                    ", which holds the unsigned type ", TypeStr(leaf)));
                r.type = t;
                r.Set(TempRoot(), false);
            } else {
                return fail(cat("cannot negate a value of type ", TypeStr(t)));
            }
            return r;
        case T_BITNOT:
            if (!IsIntT(t)) return fail(cat("~ requires an integer, got ", TypeStr(t)));
            // `~c` of a constant c >= 0 depends on the width it is computed
            // at (`~4` is 251 as a u8), so it adapts as `~(1 << k)` does
            // rather than folding to i64's -5.
            if (v.ck == CK_INT && !v.uns && v.ival >= 0) {
                r.type = ast.inttypes[IS_I64];
                r.flexint = r.notconst = true;
                r.litlo = r.lithi = v.ival;
                r.constfrom = v.constfrom;
                if (!trial) {
                    u->child->exprtype = r.type;
                    u->flexint = true;
                }
                return r;
            }
            if (v.ck == CK_INT) {
                r.type = ast.inttypes[v.uns ? IS_U64 : IS_I64];
                r.ck = CK_INT;
                r.ival = ~v.ival;
                r.uns = v.uns && r.ival < 0;
                r.constfrom = v.constfrom;
                if (!trial) u->child->exprtype = r.type;
                return r;
            }
            r.type = t;
            if (v.flexint) {
                r.flexint = true;
                r.litlo = v.litlo;
                r.lithi = v.lithi;
            }
            if (!trial) u->flexint = r.flexint;
            return r;
        default:
            assert(false);
            return Val {};
    }
}

// An integer value converted to the float type ft (§6.3): a constant stays
// one, now of the float's value; a literal parameter is one only where it
// is an integer.
inline void TypeCheck::IntToFloat(Val &v, TypeExpr *ft) {
    if (v.ck == CK_INT) {
        v.ck = CK_FLT;
        v.fval = v.uns ? (double)(uint64_t)v.ival : (double)v.ival;
        if (IsF32(ft)) v.fval = v.uns ? (double)(float)(uint64_t)v.ival : (double)(float)v.ival;
        v.uns = false;
    }
    v.unsized = false;
    v.unsizedparam = nullptr;
    v.litint = false;
    v.flexint = false;
    v.nonneg = false;
    v.lvalue = false;
    v.type = ft;
}

// An integer converted to a float (§6.3) is a node of its own, an implicit
// cast, which a later check of the node retargets rather than wraps again:
// the conversion then survives whatever the optimizer makes of the integer
// expression, such as an inlined call or a block reduced to its value.
// `from` is the integer's type.
inline void TypeCheck::ToFloat(Node *&n, TypeExpr *from, TypeExpr *ft) {
    auto a = Is<AsCast>(n);
    if (!a || !a->implicit) {
        n->exprtype = from;
        a = ast.New<AsCast>(n->line, n, ft, false);
        a->implicit = true;
        n = a;
    }
    a->type = a->totype = ft;
    a->exprtype = ft;
}

// A float of literals and integers (Val::litfloat) takes the float type t
// its destination or other operand has: each node computing it, down to its
// literals and the conversions of its integers, and a construct's branches
// (RetypeBranches). A constant part keeps its own nodes, which the optimizer
// folds at full precision before the result rounds to t, as a constant at t
// is anywhere.
inline void TypeCheck::RetypeFlex(Node *&n, TypeExpr *t) {
    n->exprtype = t;
    if (auto b = Is<Binary>(n); b && b->litfloat) {
        RetypeFlex(b->left, t);
        RetypeFlex(b->right, t);
    } else if (auto u = Is<Unary>(n); u && u->litfloat) {
        RetypeFlex(u->child, t);
    } else if (auto a = Is<AsCast>(n); a && a->implicit) {
        a->type = a->totype = t;
    } else {
        RetypeBranches(n, t);
    }
}

// An integer computed from constants through a shift (Val::flexint) takes
// the integer type t its destination or other operand has: each node
// computing it, a shift's left operand but not its count, down to its
// constants and constructs of constants.
inline void TypeCheck::RetypeFlexInt(Node *n, TypeExpr *t) {
    n->exprtype = t;
    if (auto b = Is<Binary>(n); b && b->flexint) {
        RetypeFlexInt(b->left, t);
        if (b->op != T_SHL && b->op != T_SHR) RetypeFlexInt(b->right, t);
    } else if (auto u = Is<Unary>(n); u && u->flexint) {
        RetypeFlexInt(u->child, t);
    } else {
        RetypeBranches(n, t);
    }
}

// ------------------------------------------------------------------
// Redundant casts (§6.3). Where an explicit cast's operand converts to its
// type implicitly (Converts), the checker follows the value the node would
// have without the cast (CastAlt::alt) up the expression, and each consumer
// judges it: a typed destination, an operator, a call's resolution, a cast
// around it; or, where the difference is one its own consumer can still
// tell, follows its own value on. Code whose types differ between
// specializations (InGenericCode) is not judged.

// Whether the code being checked is generic -- in a function with type
// parameters or untyped ones, in a function value's body, or in a function
// or default declared in one -- so that the types around a cast may differ
// from one specialization to the next (§7.7).
inline bool TypeCheck::InGenericCode() {
    auto generic = [](const SFunction *sf) { return sf && sf->IsGeneric(); };
    for (auto i = (int)frames.size() - 1; i >= 0;) {
        auto &fr = frames[i];
        if (fr.isfunval && !fr.isdefault) return true;
        if (generic(fr.sf) || generic(fr.defaultfn)) return true;
        for (auto sp = fr.lexspec; sp; sp = sp->lexparent)
            if (!sp->bindings.empty() || generic(sp->sf)) return true;
        // A default names only what its declaration's top level does.
        if (fr.isdefault || fr.lexframe < 0 || fr.lexframe >= i) return false;
        i = fr.lexframe;
    }
    return false;
}

// Whether the numeric value v converts to the numeric type t implicitly
// (§6.3): FitsAt's rules for numbers, recording nothing. A literal parameter
// only widens: whether its literal fits a narrower type is each call site's
// question, which the cast answers at run time.
inline bool TypeCheck::Converts(const Val &v, TypeExpr *t) {
    auto vt = LoadType(v.type);
    if (t->kind == TY_INT) {
        if (vt->kind != TY_INT) return false;
        if (t->ix) return IndexFits(vt, t);
        if (IsIndexOpt(vt)) return false;
        if (vt->intstorage == t->intstorage) return true;
        if (v.ck == CK_INT || (v.litint && t->intstorage != IS_VARINT))
            return v.litint ? ConstsFit(v, t->intstorage)
                            : FitsIntStorage(v.ival, v.uns, t->intstorage);
        if (t->intstorage == IS_VARINT) return vt->intstorage != IS_U64;
        return ImplicitInt(vt->intstorage, t->intstorage);
    }
    if (t->kind != TY_FLT) return false;
    if (vt->kind == TY_INT) return !IsIndexOpt(vt);
    if (vt->kind != TY_FLT) return false;
    return vt->fltstorage == t->fltstorage || (IsF32(t) ? LitFloat(v) : IsF32(vt));
}

// Whether two numeric values are the same to whatever consumes them: of one
// type, the same constant or none, and adapting alike (§6.3).
inline bool TypeCheck::SameNumVal(const Val &a, const Val &b) {
    if (!a.type || !b.type || !SameNum(LoadType(a.type), LoadType(b.type))) return false;
    if (a.ck != b.ck || a.litfloat != b.litfloat || a.litint != b.litint ||
        a.flexint != b.flexint || a.unsized != b.unsized || a.notconst != b.notconst)
        return false;
    if (a.notconst && a.litlo != b.litlo) return false;
    if (a.ck == CK_INT && (a.ival != b.ival || a.uns != b.uns)) return false;
    if (a.ck == CK_FLT && a.fval != b.fval) return false;
    return !a.litint || (a.litlo == b.litlo && a.lithi == b.lithi);
}

// Whether the operand of the cast a follows, without the cast, reaches type
// `at` as it now does through it: computed alike -- a float of literals or a
// construct of constants at the type the cast gives it, and a construct that
// a destination gives its type (`typed`) at the one it has -- and converted
// to the same value, an integer rounding to the cast's float type only where
// that is `at`.
inline bool TypeCheck::SameReach(const CastAlt &a, TypeExpr *at, bool typed) {
    auto &cv = a.operand;
    auto st = LoadType(cv.type), tt = a.cast->totype;
    if ((cv.litfloat && cv.ck == CK_NONE) || cv.litint) return SameNum(st, tt) && SameNum(tt, at);
    if (typed && IsBranchConstruct(a.cast->child) && !SameNum(st, at)) return false;
    auto rounds = IsIntT(st) ? tt->kind == TY_FLT : !SameNum(st, tt);
    return !rounds || SameNum(tt, at);
}

// Whether a followed value reaches type `at` as the cast's value does: the
// cast's own operand as SameReach says, a float of literals the deletion
// leaves where it settles.
inline bool TypeCheck::Reaches(const CastAlt &a, TypeExpr *at, bool typed) {
    return a.pending ? !a.settle || SameNum(at, a.settle) : SameReach(a, at, typed);
}

// The explicit cast x of cv, whose value is v (AsCast::Check). A cast the
// checker followed to the operand is judged by what x makes of it: where x
// may go as well, that verdict holds only while x stays. x is followed where
// its operand converts to its type implicitly, outside generic code.
inline void TypeCheck::NoteCast(AsCast *x, const Val &raw, const Val &cv, const Val &v) {
    auto removable = !InGenericCode() && Converts(cv, x->totype);
    if (auto it = castalts.find(x->child); it != castalts.end()) {
        auto a = it->second;
        // x's value is of its type whatever it converts. Its operand is
        // checked with no type, so a float of literals it leaves computes at
        // f64.
        auto same = a.pending ? !a.settle || !IsF32(a.settle) : SameReach(a, x->totype, false);
        CastVerdict(a, same ? CastReason(a, a.reach ? a.reach : x->totype, !a.pending) : "",
                    removable ? x->Origin() : nullptr);
    }
    if (!removable) return;
    CastAlt a;
    a.cast = x;
    a.operand = a.alt = cv;
    a.raw = raw;
    castalts[x] = a;
    if (!SameNumVal(cv, v)) casttyped.insert(x);
}

// n's value without a followed cast is tv where it is v, and n computed the
// operand at `at`. The same value makes the cast redundant. A float of
// literals where v is a plain float computes at the type it settles at: n's
// consumer judges that, as it judges a value that differs from v in no more
// than how it adapts (a constant). Anything else keeps the cast.
inline void TypeCheck::FollowCast(Node *n, const CastAlt &a, const Val &tv, const Val &v,
                                  TypeExpr *at) {
    if (!tv.type) return CastVerdict(a, "");
    auto next = a;
    next.alt = tv;
    next.pending = true;
    if (tv.litfloat && !v.litfloat && v.type->kind == TY_FLT) {
        // It has to settle at the type v computes at: the cast's, or that of
        // the float of literals its own operand is.
        auto &cv = a.operand;
        auto settle = a.pending                        ? a.settle
                      : cv.litfloat && cv.ck == CK_NONE ? LoadType(cv.type)
                                                        : a.cast->totype;
        if (!settle || !SameNum(settle, LoadType(v.type)) || !Reaches(a, settle, false))
            return CastVerdict(a, "");
        next.settle = settle;
        next.reach = a.reach ? a.reach : settle;
    } else {
        if (!Reaches(a, at, false)) return CastVerdict(a, "");
        if (SameNumVal(tv, v)) return CastVerdict(a, CastReason(a, a.reach ? a.reach : at));
        if (!SameNum(LoadType(tv.type), LoadType(v.type)) || tv.litfloat || v.litfloat ||
            tv.litint || v.litint || tv.flexint || v.flexint)
            return CastVerdict(a, "");
        next.settle = nullptr;
        next.reach = a.reach ? a.reach : at;
    }
    castalts[n] = next;
    casttyped.insert(n);
}

// b's operands' followed casts, judged by b's value without each: the value
// of NumericBinary's trial (FollowCast), or for a comparison the type it
// compares at. Where both operands' values would differ without their
// casts (casttyped), each deletion is judged with the other's as well: both
// may go where b's value stays the same all three ways; where it does not
// survive both, one may go, the right one where it can, the left operand
// keeping the type as the reader meets it first.
inline void TypeCheck::JudgeBinaryCasts(Binary *b, Node *l, Node *r, const Val &lv,
                                        const Val &rv, const Val &v, TypeExpr *ct) {
    if (castalts.empty()) return;
    auto itl = castalts.find(l);
    auto itr = castalts.find(r);
    if (itl == castalts.end() && itr == castalts.end()) return;
    auto cmp = v.type->kind == TY_BOOL;
    auto same = [&](const Val &tv, TypeExpr *tct) {
        return tv.type && (cmp ? SameNum(tct, ct) : SameNumVal(tv, v));
    };
    CastAlt alts[2];
    Val tvs[2];
    TypeExpr *tcts[2] = { nullptr, nullptr };
    bool has[2] = { itl != castalts.end(), itr != castalts.end() };
    bool alone[2] = { false, false };
    for (auto s = 0; s < 2; s++) {
        if (!has[s]) continue;
        alts[s] = (s ? itr : itl)->second;
        tvs[s] = NumericBinary(b, s ? lv : alts[s].alt, s ? alts[s].alt : rv, tcts[s], true);
        alone[s] = same(tvs[s], tcts[s]) && Reaches(alts[s], tcts[s], false);
    }
    auto both = casttyped.count(l) && casttyped.count(r);
    auto together = false;
    if (both) {
        TypeExpr *tct = nullptr;
        auto tv = NumericBinary(b, alts[0].alt, alts[1].alt, tct, true);
        together = same(tv, tct) && Reaches(alts[0], tct, false) && Reaches(alts[1], tct, false);
    }
    for (auto s = 0; s < 2; s++) {
        if (!has[s]) continue;
        auto &a = alts[s];
        if (!cmp && !both) {
            FollowCast(b, a, tvs[s], v, tcts[s]);
            continue;
        }
        auto redundant = alone[s] && (!both || together || (s ? true : !alone[1]));
        CastVerdict(a, redundant ? CastReason(a, a.reach ? a.reach : tcts[s]) : "");
    }
}

// u's operand's followed cast, judged by u's value without it, as an
// operator's are (JudgeBinaryCasts).
inline void TypeCheck::JudgeUnaryCast(Unary *u, Node *c, const Val &r) {
    if (castalts.empty()) return;
    auto it = castalts.find(c);
    if (it == castalts.end()) return;
    auto a = it->second;
    auto tr = NumericUnary(u, a.alt, true);
    FollowCast(u, a, tr, r, tr.type ? LoadType(tr.type) : nullptr);
}

// The value of n meets its destination: of type dt, or of none, where n's
// own type is what it binds (an inferred `let`, a branch of a construct with
// no type, a rendered argument); v is n's value as checked. A followed cast
// is redundant where the value without it converts to dt as n's does, or
// with no type is the same. An argument of a builtin its call takes for
// want of a function of its name is not judged: a function might take it
// without the cast.
inline void TypeCheck::JudgeCastAt(Node *n, TypeExpr *dt, const Val &v) {
    if (castalts.empty()) return;
    auto it = castalts.find(n);
    if (it == castalts.end()) return;
    auto a = it->second;
    auto &tv = a.alt;
    auto same = false;
    if (builtinfallback.count(n)) {
        same = false;
    } else if (!dt) {
        dt = LoadType(v.type);
        same = SameNumVal(tv, v);
    } else {
        same = (dt->kind == TY_INT || dt->kind == TY_FLT) && Converts(tv, dt) &&
               Reaches(a, dt, true);
    }
    CastVerdict(a, same ? CastReason(a, a.reach ? a.reach : dt) : "");
}

// Why deleting the cast a follows would leave the program the same, where
// its operand reaches type `reach` without it; `bycast`: through a cast
// around it.
inline string TypeCheck::CastReason(const CastAlt &a, TypeExpr *reach, bool bycast) {
    auto &cv = a.operand;
    auto st = LoadType(cv.type), tt = a.cast->totype;
    auto what = ExprStr(a.cast->child);
    auto an = [&](TypeExpr *t) {
        auto s = TypeStr(t);
        return cat(s[0] == 'i' || s[0] == 'f' ? "an " : "a ", s);
    };
    auto literal = cv.ck != CK_NONE || cv.litint || cv.litfloat;
    if (!literal && SameNum(st, tt)) return cat(what, " is already ", TypeStr(tt));
    if (bycast) return cat("the cast to ", TypeStr(reach), " around it converts ", what, " as well");
    if (!literal && SameNum(st, reach)) return cat(what, " is already ", TypeStr(reach), " here");
    if (cv.ck == CK_INT && IsIntT(reach))
        return cat(cv.constfrom ? cat(what, " is ", ConstStr(cv), ", which") : ConstStr(cv),
                   " fits ", TypeStr(reach), " here");
    if (cv.ck != CK_NONE || cv.litfloat) return cat(what, " is ", an(reach), " here");
    if (cv.litint)
        return cat("its constants ", cv.litlo, " to ", cv.lithi, " fit ", TypeStr(reach), " here");
    return cat(an(st), " converts to ", TypeStr(reach), " implicitly here");
}

// A check's verdict on the cast a follows (its clone in this
// specialization): redundant for `reason`, or with none not. A verdict
// reached at the cast `dependson` holds only while that one stays. It waits
// as a warning does while the check may be repeated (Warn), and
// ReportRedundantCasts weighs every check's.
inline void TypeCheck::CastVerdict(const CastAlt &a, const string &reason,
                                   const AsCast *dependson) {
    if (quiet) return;
    Warning w;
    w.cast = a.cast->Origin();
    w.redundant = !reason.empty();
    if (w.redundant) {
        w.diag.where = LocOf(a.cast);
        w.diag.message = cat("redundant `as", a.cast->unchecked ? "! " : " ",
                             TypeStr(a.cast->totype), "`: ", reason);
        w.dependson = dependson;
    }
    if (WarningsHeld()) cur.pendingwarnings.push_back(std::move(w));
    else castverdicts.push_back(std::move(w));
}

// Once the whole program is checked, a cast warns, in source order, where
// every verdict on it found it redundant and no cast a verdict was reached at
// warns itself.
inline void TypeCheck::ReportRedundantCasts() {
    FlushWarnings();
    struct Tally {
        size_t first = SIZE_MAX;
        bool needed = false;
        vector<const AsCast *> deps;
    };
    unordered_map<const AsCast *, Tally> tally;
    for (size_t i = 0; i < castverdicts.size(); i++) {
        auto &w = castverdicts[i];
        auto &t = tally[w.cast];
        if (!w.redundant) {
            t.needed = true;
            continue;
        }
        if (w.dependson) t.deps.push_back(w.dependson);
        if (t.first == SIZE_MAX) t.first = i;
    }
    unordered_map<const AsCast *, bool> warns;
    function<bool(const AsCast *)> warn = [&](const AsCast *x) {
        if (auto it = warns.find(x); it != warns.end()) return it->second;
        auto it = tally.find(x);
        auto w = it != tally.end() && !it->second.needed && it->second.first != SIZE_MAX;
        if (w)
            for (auto d : it->second.deps) w = w && !warn(d);
        return warns[x] = w;
    };
    vector<size_t> out;
    for (auto &[x, t] : tally) if (warn(x)) out.push_back(t.first);
    auto key = [&](size_t i) {
        auto l = castverdicts[i].cast->line;
        return tuple(l.fileidx, l.line, i);
    };
    sort(out.begin(), out.end(), [&](size_t i, size_t j) { return key(i) < key(j); });
    for (auto i : out) ast.Warn(castverdicts[i].diag);
}

// A name in a compile-time size, capacity or fill count, or in an integer
// match pattern, checked in the scope it is written in. It resolves as any
// name does (§11.1): a local of the name -- a parameter, or a variable around
// a nested function or a block --, a type parameter or a nested function
// hides the global of the name and is no constant (§3.3, §8.1).
// ConstIntValue cannot tell, and takes the global: a size is evaluated
// wherever its type is compared, in another scope as often as not. In a
// parameter default, which names what a top-level declaration would, a name
// its scope makes something else is an error as well (DefaultScopeName).
inline void TypeCheck::ConstName(Ident *id, const char *what) {
    if (!id->expansionerror.empty()) Error(id, string(id->expansionerror));
    if (auto vd = LookupVar(id->name, id->ns); vd && !vd->isglobal)
        Error(id, cat(what, " ", id->name, " names a local variable, not a constant"));
    const FnValBind *fn;
    if (auto t = LookupTypeParam(id->name, fn); t && t->kind == TY_CONSTARG) {
        id->genericint = t->constarg;
        return;
    }
    if (auto kind = ScopeNameKind(id->name))
        Error(id, cat(what, " ", id->name, " names a ", kind, ", not a constant"));
    DefaultScopeName(id->name, id, false);
}

inline void TypeCheck::ConstNames(Node *n, const char *what) {
    ConstExprNames(n, what, [&](Ident *id, const char *w) { ConstName(id, w); });
}

// The sizes and capacities of a type written in the scope being checked: an
// annotation, a type argument, a literal's type, or a nested function's or
// a trailing block's signature. A type that comes from elsewhere -- a
// field's, one a type parameter is bound to, an alias's -- was checked where
// it is written.
inline void TypeCheck::ConstNamesIn(TypeExpr *t, const vector<GenericParam> *own) {
    SizeNames(t, [&](Ident *id, const char *w) {
        // Array types are shared between specializations; Subst replaces a
        // direct extent with a new literal. Never attach a binding to it here.
        if (id->generic_extent) {
            if (own)
                for (auto &g : *own) if (g.integer && g.name == id->name) return;
            if (auto vd = LookupVar(id->name, id->ns); vd && !vd->isglobal)
                Error(id, cat(w, " ", id->name, " names a local variable, not a constant"));
            return;
        }
        const FnValBind *fn;
        if (auto b = LookupTypeParam(id->name, fn); b && b->kind == TY_CONSTARG)
            Error(id, "an integer generic array extent must be a direct parameter name");
        ConstName(id, w);
    });
}

// A size in the parameter or result types of a function or a block names
// none of its parameters or type parameters: there the name means the
// parameter, which holds an argument, or the type parameter, which stands
// for a type, no constant, and hides the global of the name (§3.3, §11.1).
inline void TypeCheck::SignatureNames(const vector<Param> &params,
                                      const vector<TypeExpr *> &rets,
                                      const vector<GenericParam> &generics) {
    auto check = [&](TypeExpr *t) {
        SizeNames(t, [&](Ident *id, const char *what) {
            for (auto &p : params)
                if (p.name == id->name)
                    Error(id, cat(what, " ", id->name, " names a parameter, not a constant"));
        });
        TypeParamSizes(t, generics);
    };
    for (auto &p : params)
        if (p.type) check(p.type);
    for (auto t : rets) check(t);
}

// A size in t naming one of the type parameters in `generics`: a function's
// in its signature, a generic struct's or enum's in its fields' types.
inline void TypeCheck::TypeParamSizes(TypeExpr *t, const vector<GenericParam> &generics) {
    SizeNames(t, [&](Ident *id, const char *what) {
        for (auto &g : generics)
            if (g.name == id->name) {
                if (g.integer && id->generic_extent) continue;
                if (g.integer) Error(id, "an integer generic array extent must be a direct parameter name");
                Error(id, cat(what, " ", id->name, " names a type parameter, not a constant"));
            }
    });
}

inline int64_t TypeCheck::FillCount(Node *n) {
    ConstNames(n, "array fill count");
    return ConstIntOrError(n, "array fill count");
}

// Array extents and fill counts obey the same integer types as expressions
// (§3.3, §6.1–6.2). Keep known values separate from literal adaptability:
// a named u8 constant is known here, but N + 1 still computes at u8 width.
// This runs even while type declarations are validated, before globals have
// been checked, so resolve their initializers without evaluating runtime code
// or attaching caller-local bindings to the shared expression nodes. A name
// is the global of the name; where the expression is written, a local of
// the name is an error (ConstName).
inline bool TypeCheck::ConstIntValue(Node *n, Val &v, bool &literal,
                                     set<VarDecl *> &visiting, ConstUse *use) {
    if (auto i = Is<IntLit>(n)) {
        v.type = i->fixedtype ? i->fixedtype : ast.inttypes[i->uns ? IS_U64 : IS_I64];
        v.ck = CK_INT;
        v.ival = i->val;
        v.uns = i->uns;
        literal = !i->fixedtype;
        return true;
    }
    if (auto id = Is<Ident>(n)) {
        if (id->genericint) {
            v.type = ast.inttypes[IS_I64];
            v.ck = CK_INT;
            v.ival = *id->genericint;
            literal = false;
            return true;
        }
        auto g = ast.LookupGlobal(id->name, id->ns);
        if (!g || g->isvar || g->inits.size() != 1) return false;
        if (use && use->integers) {
            auto it = use->integers->find(g);
            if (it != use->integers->end()) {
                v = it->second.first;
                literal = it->second.second;
                return true;
            }
        }
        if (!visiting.insert(g).second)
            Error(n, cat("cycle in constant initializer: ", id->name));
        if (use) {
            // The first global on the way is one the use names itself.
            if (visiting.size() == 1) use->named = g->defs[0];
            RelyOnConstant(*use, g->defs[0]);
        }
        auto ok = ConstIntValue(g->inits[0], v, literal, visiting, use);
        visiting.erase(g);
        if (!ok) return false;
        if (g->type) {
            auto t = g->type;
            if (!IsIntT(t)) return false;
            if (v.notconst) {
                // The initializer's `~c` at the width the annotation gives.
                if (!FitsIntStorage(v.litlo, false, t->intstorage)) Error(n, ConstsNoFit(v, t));
                v.ival = WrapStorage(v.ival, t->intstorage);
                v.uns = t->intstorage == IS_U64 && v.ival < 0;
                v.notconst = false;
            }
            if (!FitsIntStorage(v.ival, v.uns, t->intstorage))
                Error(n, cat("constant ", ConstStr(v), " does not fit ", TypeStr(t)));
            v.type = ast.PlainOf(t);
            v.uns = t->intstorage == IS_U64 && v.ival < 0;
            literal = false;
        } else if (g->defs[0]->assigned && !g->defs[0]->constlit) {
            literal = false;
        }
        if (use) {
            if (!use->integers) use->integers.emplace();
            use->integers->try_emplace(g, v, literal);
        }
        return true;
    }
    if (auto u = Is<Unary>(n)) {
        if (u->op != T_MINUS && u->op != T_BITNOT) return false;
        if (!ConstIntValue(u->child, v, literal, visiting, use)) return false;
        // A constant a check gives no type of its own: a literal, or a named
        // constant, which only its annotation would give one.
        auto adapts = literal;
        if (auto id = Is<Ident>(u->child); id && !id->genericint) {
            auto g = ast.LookupGlobal(id->name, id->ns);
            adapts = g && !g->type;
        }
        auto s = v.type->intstorage;
        if (u->op == T_MINUS) {
            if (v.uns && (!literal || v.ival != INT64_MIN))
                Error(n, "negated constant too large for i64");
            if (!literal && IsUnsigned(s))
                Error(n, cat("cannot negate a value of unsigned type ", TypeStr(v.type)));
            if (!v.uns && v.ival == INT64_MIN)
                Error(n, "signed overflow in constant expression");
            v.ival = (int64_t)(0u - (uint64_t)v.ival);
            if (literal) v.type = ast.inttypes[IS_I64];
            v.uns = false;
            v.notconst = false;
        } else if (adapts && s == IS_I64 && !v.notconst && v.ival >= 0) {
            // `~c` of such a constant c >= 0 is ~c at the width it is used
            // at (Val::notconst, NumericUnary), i64's here.
            v.notconst = true;
            v.litlo = v.lithi = v.ival;
            v.ival = ~v.ival;
        } else {
            v.ival = ~v.ival;
            auto bits = IntBits(s);
            if (IsUnsigned(s) && bits < 64)
                v.ival = (int64_t)((uint64_t)v.ival & ((1ull << bits) - 1));
            v.uns = s == IS_U64 && v.ival < 0;
            v.notconst = false;
        }
        if (!FitsIntStorage(v.ival, v.uns, v.type->intstorage))
            Error(n, "signed overflow in constant expression");
        return true;
    }
    if (auto b = Is<Binary>(n)) {
        switch (b->op) {
            case T_PLUS: case T_MINUS: case T_MUL: case T_DIV: case T_MOD:
            case T_BITAND: case T_BITOR: case T_XOR: case T_SHL: case T_SHR: break;
            default: return false;
        }
        Val l, r;
        bool llit, rlit;
        if (!ConstIntValue(b->left, l, llit, visiting, use) ||
            !ConstIntValue(b->right, r, rlit, visiting, use)) return false;
        if (b->op == T_SHL || b->op == T_SHR) {
            v.type = l.type;
        } else {
            auto lf = l, rf = r;
            if (!llit) lf.ck = CK_NONE;
            if (!rlit) rf.ck = CK_NONE;
            v.type = UnifyNumeric(n, b->op, lf, rf, l.type, r.type);
            auto wrapnot = [&](Val &op) {
                if (!op.notconst) return;
                if (!FitsIntStorage(op.litlo, false, v.type->intstorage))
                    Error(n, ConstsNoFit(op, v.type));
                op.ival = WrapStorage(op.ival, v.type->intstorage);
                op.uns = v.type->intstorage == IS_U64 && op.ival < 0;
                op.notconst = false;
            };
            wrapnot(l);
            wrapnot(r);
        }
        if (b->op == T_DIV && !IsUnsigned(v.type->intstorage) &&
            l.ival == INT64_MIN && r.ival == -1)
            Error(n, "constant division overflow");
        FoldInt(b->op, l, r, v, n);
        if (v.ck != CK_INT) Error(n, "signed overflow in constant expression");
        literal = llit && rlit;
        return true;
    }
    if (auto d = Is<Dot>(n)) {
        // `X.len` / `X.cap`, an i64 as anywhere else, which adapts as no
        // literal does.
        auto id = Is<Ident>(d->obj);
        auto bd = LookupBuiltin(d->name);
        if (!id || !bd || (bd->kind != B_LEN && bd->kind != B_CAP)) return false;
        int64_t extent;
        if (!ConstExtent(id, bd->kind == B_CAP, extent, visiting, use)) return false;
        v.type = ast.inttypes[IS_I64];
        v.ck = CK_INT;
        v.ival = extent;
        v.uns = false;
        literal = false;
        return true;
    }
    return false;
}

// The length (`cap`: the capacity) of the global id names, where that is
// fixed before the program runs (§3.3): the size of its written fixed-array
// type (`cap`: the capacity of its written limited one), or else the length
// of the array literal, fill literal or string literal it is initialized to,
// or of the global it copies. As a named constant's value is, it is read off
// the declaration, which may not have been checked yet. A length its written
// type fixes nothing can change; whether one its initializer gives can, the
// type that gives the global decides (RelyOnExtent).
inline bool TypeCheck::ConstExtent(Ident *id, bool cap, int64_t &extent,
                                   set<VarDecl *> &visiting, ConstUse *use) {
    if (id->genericint) return false;   // An integer has neither .len nor .cap.
    auto g = ast.LookupGlobal(id->name, id->ns);
    if (!g || g->byref || g->reusable || g->names.size() != 1 || g->inits.size() > 1)
        return false;
    if (!visiting.insert(g).second)
        Error(id, cat("cycle in constant initializer: ", id->name));
    if (use && visiting.size() == 1) use->named = g->defs[0];
    auto ok = false;
    Val v;
    bool literal;
    if (auto t = g->type) {
        if (t->kind == TY_ARRAY && t->arr->sizeexpr &&
            t->arr->akind == (cap ? A_LIMITED : A_FIXED) &&
            ConstIntValue(t->arr->sizeexpr, v, literal, visiting, use)) {
            extent = v.ival;
            ok = true;
        }
    } else if (!g->inits.empty()) {
        auto init = g->inits[0];
        if (cap) {
            if (auto from = Is<Ident>(init)) ok = ConstExtent(from, cap, extent, visiting, use);
        } else if (auto al = Is<ArrayLit>(init); al && !al->capexpr) {
            if (!al->fillcount) {
                extent = (int64_t)al->elems.size();
                ok = true;
            } else if (ConstIntValue(al->fillcount, v, literal, visiting, use)) {
                extent = v.ival;
                ok = true;
            }
        } else if (auto s = Is<StrLit>(init)) {
            extent = (int64_t)s->val.size();
            ok = true;
        } else if (auto from = Is<Ident>(init)) {
            ok = ConstExtent(from, cap, extent, visiting, use);
        }
        if (ok && use) RelyOnExtent(*use, g->defs[0], cap);
    }
    visiting.erase(g);
    return ok;
}

// All scalar leaves integers, or all floats; only structs and fixed
// arrays compose; the value must be fixed-size (a constructed result). No
// leaf is of an index or bound type: arithmetic on one computes a plain
// integer (§3.11), which the result's leaf of that type could not hold.
inline bool TypeCheck::ElementwiseOK(TypeExpr *t) {
    if (t->kind == TY_STRUCT && t->struc->st->isroot) return false;
    int isint = -1;
    function<bool(TypeExpr *)> rec = [&](TypeExpr *t2) -> bool {
        switch (t2->kind) {
            case TY_INT:
                if (t2->intstorage == IS_VARINT || t2->ix) return false;
                if (isint == 0) return false;
                isint = 1;
                return true;
            case TY_FLT:
                if (isint == 1) return false;
                isint = 0;
                return true;
            case TY_STRUCT: {
                auto inst = GetStructInst(t2);
                for (size_t i = 0; i < inst->ftypes.size(); i++)
                    if (inst->ftypes[i] && !rec(inst->ftypes[i])) return false;
                return true;
            }
            case TY_ARRAY:
                return t2->arr->akind == A_FIXED && rec(t2->arr->sub);
            default:
                return false;
        }
    };
    return (t->kind == TY_STRUCT || t->kind == TY_ARRAY) && rec(t);
}

// An unsigned integer leaf of an elementwise aggregate, or null.
inline TypeExpr *TypeCheck::UnsignedLeaf(TypeExpr *t) {
    switch (t->kind) {
        case TY_INT: return IsUnsigned(t->intstorage) ? t : nullptr;
        case TY_STRUCT:
            for (auto ft : GetStructInst(t)->ftypes)
                if (auto leaf = ft ? UnsignedLeaf(ft) : nullptr) return leaf;
            return nullptr;
        case TY_ARRAY: return UnsignedLeaf(t->arr->sub);
        default: return nullptr;
    }
}

// Scaling keeps the aggregate's nominal type, so every leaf must accept
// the same scalar type. Mixed-width aggregates still have their ordinary
// aggregate/aggregate arithmetic, but no implicit broadcast conversion.
inline TypeExpr *TypeCheck::ElementwiseScalarType(TypeExpr *t) {
    if (!ElementwiseOK(t)) return nullptr;
    TypeExpr *leaf = nullptr;
    function<bool(TypeExpr *)> rec = [&](TypeExpr *tt) {
        if (tt->kind == TY_STRUCT) {
            for (auto ft : GetStructInst(tt)->ftypes)
                if (ft && !rec(ft)) return false;
            return true;
        }
        if (tt->kind == TY_ARRAY) return rec(tt->arr->sub);
        if (!leaf) leaf = LoadType(tt);
        return TopConstEq(leaf, tt);
    };
    return rec(t) ? leaf : nullptr;
}

inline Val TypeCheck::CheckVariantConst(Dot *d, SEnum *en, TypeExpr *written) {
    if (!written && !en->generics.empty())
        Error(d, cat("generic enum ", en->name, " needs type arguments to name a variant"));
    auto t = ast.EnumOf(en, written ? written->enu->args : vector<TypeExpr *> {}, false, d->line);
    auto inst = GetEnumInst(t);
    auto found = en->FindVariant(d->name);
    if (!found && en->broken) throw Abandoned {};
    if (!found) Error(d, cat("enum ", en->name, " has no variant named ", d->name));
    if (found->has_payload) {
        auto spelled = written ? TypeStr(t) : string(en->name);
        Error(d, cat("variant ", spelled, ".", d->name,
                     " has a payload; construct it with ", spelled, ".", d->name, " { ... }"));
    }
    d->variantconst = found;
    d->einst = inst;
    if (!inst->allfixed || inst->selfrel) t->enu->varmode = true;
    Val v;
    v.type = t;
    return v;
}

// ------------------------------------------------------------------
// Struct and variant literals (§4.2). The per-node entry is
// StructLit::Check in typecheck_nodes.h.

// Storing a harmless read can still check a destination's capacity, length
// prefix or relative offset. Be conservative about adaptations; literals'
// counts have already been checked against their own expression type.
inline bool TypeCheck::InitOrderStoreSafe(Node *n, TypeExpr *dest) {
    if (!n || !dest || dest->kind == TY_VOID) return true;
    if (HasRelRefT(dest, true)) return Is<NullLit>(n) != nullptr;
    if (auto b = Is<Block>(n)) return InitOrderStoreSafe(b->tail, dest);
    if (auto i = Is<IfExpr>(n))
        return InitOrderStoreSafe(i->thenb, dest) && InitOrderStoreSafe(i->elseb, dest);
    if (auto m = Is<MatchExpr>(n)) {
        for (auto &arm : m->arms) if (!InitOrderStoreSafe(arm.body, dest)) return false;
        return true;
    }
    if (dest->kind != TY_ARRAY) return true;
    // exprtype is the receiving slot after MustFit, so recover a read's
    // storage type or a call's declared result rather than trusting it.
    TypeExpr *from = nullptr;
    if (Is<StrLit>(n) || Is<ArrayLit>(n)) from = n->exprtype;
    else if (auto id = Is<Ident>(n); id && id->vdef) from = id->vdef->type;
    else if (auto c = Is<Call>(n)) {
        if (c->defaultinit) return InitOrderStoreSafe(c->defaultinit, dest);
        if (c->spec && c->spec->rets.size() == 1) from = c->spec->rets[0];
    } else if (auto u = Is<Unary>(n); u && u->op == T_BITAND)
        return InitOrderStoreSafe(u->child, dest);
    if (from) from = LoadType(from->kind == TY_REF ? from->ref->sub : from);
    return from && TypeEq(from, dest);
}

// Source-order flexibility must not depend on optimization or debug mode.
// Prove that an initializer neither changes observable state nor can abort
// or leave its enclosing function. Unknown forms/calls are conservative.
// Two such expressions may read shared mutable state: neither can change it.
inline bool TypeCheck::InitOrderSafe(Node *n, set<FnSpec *> &visiting, FnSpec *callee) {
    if (!n) return true;
    auto safe = [&](Node *child) { return InitOrderSafe(child, visiting, callee); };
    if (Is<IntLit>(n) || Is<FltLit>(n) || Is<BoolLit>(n) || Is<StrLit>(n) ||
        Is<NullLit>(n) || Is<SelfRef>(n) || Is<Ident>(n)) return true;
    if (auto d = Is<Dot>(n)) return d->variantconst || safe(d->obj);
    if (auto u = Is<Unary>(n)) {
        // Implicit reference conversions have a typed unary node but need not
        // type its synthesized operand. Only negation needs the operand's type
        // to prove that initializer reordering cannot cross an overflow check.
        if (u->op == T_MINUS) {
            auto t = LoadType(u->child->exprtype);
            if (!IsIntT(t) && t->kind != TY_FLT) return false;
            if (IsIntT(t) && !IsUnsigned(t->intstorage)) return false;
        }
        return safe(u->child);
    }
    if (auto b = Is<Binary>(n)) {
        auto t = LoadType(b->left->exprtype);
        if (b->op == T_ANDAND || b->op == T_OROR || b->op == T_EQ || b->op == T_NEQ ||
            b->op == T_DOTEQ || b->op == T_DOTNEQ) return safe(b->left) && safe(b->right);
        if (!IsIntT(t) && t->kind != TY_FLT && t->kind != TY_BOOL) return false;
        // Signed arithmetic can fail in GS_DEBUG, division in all builds.
        if (IsIntT(t) && (b->op == T_DIV || b->op == T_MOD ||
            (!IsUnsigned(t->intstorage) &&
             (b->op == T_PLUS || b->op == T_MINUS || b->op == T_MUL)))) return false;
        return safe(b->left) && safe(b->right);
    }
    if (auto c = Is<AsCast>(n)) {
        auto from = LoadType(c->child->exprtype), to = c->totype;
        // Into an index or bound type the conversion is a bounds check, in
        // every build, whatever the widths (§3.11).
        if (to->ix) return false;
        bool lossless = IsIntT(from) && IsIntT(to) &&
            ((IsUnsigned(from->intstorage) == IsUnsigned(to->intstorage) &&
              IntBits(to->intstorage) >= IntBits(from->intstorage)) ||
             (IsUnsigned(from->intstorage) && !IsUnsigned(to->intstorage) &&
              IntBits(to->intstorage) > IntBits(from->intstorage)));
        return (c->unchecked || c->implicit || to->kind == TY_FLT || lossless) &&
               safe(c->child);
    }
    if (auto c = Is<Call>(n)) {
        if (c->defaultinit) return safe(c->defaultinit);
        auto sp = c->spec;
        if (!sp || !sp->body || sp->inprogress || !visiting.insert(sp).second) return false;
        auto args = c->ArgNodes();
        bool ok = args.size() == sp->argtypes.size() && sp->rets.size() <= 1;
        for (size_t i = 0; ok && i < args.size(); i++)
            ok = InitOrderStoreSafe(args[i], sp->argtypes[i]) && safe(args[i]);
        if (!sp->rets.empty()) ok = ok && InitOrderStoreSafe(sp->body, sp->rets[0]);
        ok = ok && InitOrderSafe(sp->body, visiting, sp);
        visiting.erase(sp);
        return ok;
    }
    if (auto r = Is<Return>(n)) {
        if (!callee || r->target != callee->sf) return false;
        if (r->vals.size() != callee->rets.size()) return false;
        for (size_t i = 0; i < r->vals.size(); i++)
            if (!InitOrderStoreSafe(r->vals[i], callee->rets[i]) || !safe(r->vals[i])) return false;
        return true;
    }
    if (auto d = Is<VarDecl>(n)) {
        // A callee may bind local values; assignment, including through an
        // alias, is deliberately not admitted by this proof.
        if (!callee) return false;
        if (d->inits.empty()) return true;
        if (d->inits.size() != d->defs.size()) return false;
        for (size_t i = 0; i < d->inits.size(); i++)
            if (!InitOrderStoreSafe(d->inits[i], d->defs[i]->type) || !safe(d->inits[i]))
                return false;
        return true;
    }
    if (auto a = Is<ArrayLit>(n)) {
        // Dynamic capacities/counts need checks and can fail.
        if (a->capexpr || (a->fillcount && !Is<IntLit>(a->fillcount))) return false;
        auto elem = a->exprtype->kind == TY_ARRAY ? a->exprtype->arr->sub : a->exprtype->sub;
        if (!InitOrderStoreSafe(a->fillval, elem)) return false;
        for (auto e : a->elems) if (!InitOrderStoreSafe(e, elem)) return false;
    } else if (auto s = Is<StructLit>(n)) {
        const auto &types = s->sinst ? s->sinst->ftypes
            : s->einst->vftypes[s->einst->en->VariantIndex(s->variant)];
        for (size_t i = 0; i < s->inits.size(); i++)
            if (!InitOrderStoreSafe(s->inits[i].val, types[s->fieldindices[i]])) return false;
    } else if (!Is<Block>(n) && !Is<IfExpr>(n) && !Is<MatchExpr>(n)) {
        // Includes indexing/slicing, mutation, loops and nonlocal exits.
        return false;
    }
    bool ok = true;
    n->Children([&](Node *child) { ok = ok && safe(child); });
    return ok;
}

// `selft` is the type of the value this literal constructs (the enum type
// for a variant literal in fixed enum mode), which is what `self` names.
inline TypeCheck::LitDeep TypeCheck::CheckInits(StructLit *sl, vector<Field> &fields,
                                               vector<TypeExpr *> &ftypes,
                                               string_view what, TypeExpr *selft) {
    LitDeep deep;
    auto named = !sl->inits.empty() && !sl->inits[0].name.empty();
    vector<bool> got(fields.size(), false);
    auto pos = 0;
    for (auto &fi : sl->inits) {
        auto idx = -1;
        CheckAccessorOwner(fi.val, fi.accessorowner, selft, sl);
        if (named) {
            for (auto i = 0; i < (int)fields.size(); i++)
                if (!fields[i].ispad && fields[i].name == fi.name) { idx = i; break; }
            if (idx < 0 && LacksByError(selft)) throw Abandoned {};
            if (idx < 0) Error(fi.val, cat(what, " has no field ", fi.name));
            if (got[idx]) Error(fi.val, cat("duplicate initializer for field ", fi.name));
        } else {
            while (pos < (int)fields.size() && (fields[pos].ispad || fields[pos].hidden)) pos++;
            if (pos >= (int)fields.size() && LacksByError(selft)) throw Abandoned {};
            if (pos >= (int)fields.size())
                Error(fi.val, cat("too many initializers for ", what));
            idx = pos++;
        }
        got[idx] = true;
        sl->fieldindices.push_back(idx);
    }
    if (sl->sourcefieldindices.empty()) sl->sourcefieldindices = sl->fieldindices;
    const auto &sourceorder = sl->sourcefieldindices;
    vector<FieldInit> ordered(fields.size());
    for (size_t i = 0; i < sl->inits.size(); i++) ordered[sl->fieldindices[i]] = sl->inits[i];
    sl->inits.clear();
    sl->fieldindices.clear();
    for (auto i = 0; i < (int)fields.size(); i++) {
        if (fields[i].ispad) continue;
        // A field no program names starts as zero: a frame not yet run.
        if (fields[i].hidden) continue;
        auto fi = ordered[i];
        fi.name = fields[i].name;
        if (!fi.val) {
            if (fields[i].defaultval) {
                fi.val = fields[i].defaultval->Clone(ast);
                fi.fromdefault = true;
            } else if (IsOptional(ftypes[i])) continue;
            else if (IsIndexOpt(ftypes[i])) fi.val = ast.New<NullLit>(sl->line);
            else if (sl->defaultall) {
                string why;
                if (!HasDefault(ftypes[i], why))
                    Error(sl, cat("missing initializer for field ", fields[i].name, " of ", what,
                                  " (it has no declared default, and ", why, ")"));
                fi.val = DefaultValue(ftypes[i], sl->line);
            }
            // No value could be written for a field of a type naming nothing.
            else if (!ast.unknowntypes.empty() && MentionsUnknown(ftypes[i])) throw Abandoned {};
            else Error(sl, cat("missing initializer for field ", fields[i].name, " of ", what,
                               " (it has no default)"));
        }
        sl->inits.push_back(fi);
        sl->fieldindices.push_back(i);
    }
    // Every initializer is in place before any is checked: each is an
    // operand of the literal, the ones before it held and the ones after it
    // still to run (HeldOperands, LaterOperands).
    for (size_t k = 0; k < sl->inits.size(); k++) {
        auto &fi = sl->inits[k];
        auto ft = ftypes[sl->fieldindices[k]];
        auto component = selft->kind == TY_STRUCT && selft->struc->st->isroot
                             ? RootComponent(rootowner, selft, sl->fieldindices[k]) : nullptr;
        DestScope ds(*this, component ? Dest(component) : curdst);
        if (Is<SelfRef>(fi.val)) CheckSelfInit(fi.val, ft, selft);
        else {
            SlotScope ss(*this, true);
            auto fv = fi.fromdefault
                          ? CheckDefaultInit(fi.val, ft, selft, sl, fields[sl->fieldindices[k]])
                          : CheckValue(fi.val, ft);
            NoteLitElem(deep, fi.val, fv, ft);
            if (component && HoldsPlainRef(ft)) NoteHolderBinding(component, fv, fi.val);
        }
    }
    // Check every inverted pair, not just expressions whose numeric position
    // changed: a mutation in the middle can stay put while a read crosses it.
    if (named) {
        vector<bool> supplied(fields.size(), false);
        for (auto idx : sourceorder) supplied[idx] = true;
        vector<int> reorderable(fields.size(), -1);
        auto safe = [&](int idx) {
            if (reorderable[idx] < 0) {
                set<FnSpec *> visiting;
                auto init = sl->InitFor(idx);
                reorderable[idx] = InitOrderStoreSafe(init, ftypes[idx]) &&
                                   InitOrderSafe(init, visiting);
            }
            return reorderable[idx] != 0;
        };
        for (size_t a = 0; a < sourceorder.size(); a++)
            for (size_t b = a + 1; b < sourceorder.size(); b++) {
                int hi = sourceorder[a], lo = sourceorder[b];
                if (hi <= lo) continue;
                bool ok = safe(lo) && safe(hi);
                // Omitted defaults keep their declaration positions. Do not
                // move an initializer across an effectful default either.
                for (int i = lo + 1; i < hi; i++)
                    if (!supplied[i] && !fields[i].ispad) ok = ok && safe(i);
                if (ok) continue;
                string order;
                for (int i = 0; i < (int)fields.size(); i++)
                    if (supplied[i]) Append(order, order.empty() ? "" : ", ", fields[i].name);
                Error(sl->InitFor(lo), cat("field initializers must follow declaration order: ",
                      fields[lo].name, " comes before ", fields[hi].name,
                      "; reordering may cross a side effect, runtime check, or nonlocal exit",
                      "; supplied fields in declaration order: ", order,
                      "; fields are evaluated and constructed front-to-back"));
            }
    }
    return deep;
}

// `self` in a field initializer: the field must hold a non-optional
// relative reference to the very value being constructed (§3.9), which is
// the one reference to it that exists before the value does. Optional
// relative references are excluded because offset 0 is their null.
inline void TypeCheck::CheckSelfInit(Node *n, TypeExpr *ft, TypeExpr *selft) {
    if (ft->kind != TY_REF || ft->ref->lenstorage < 0)
        Error(n, cat("self initializes relative-reference fields (T&<u32> and friends), "
                     "not ", TypeStr(ft)));
    if (ft->ref->optional)
        Error(n, cat("self cannot initialize the optional relative reference ",
                     TypeStr(ft), ": offset 0 is its null (§3.9)"));
    if (!TypeEq(ft->ref->sub, selft))
        Error(n, cat("self here is a value of type ", TypeStr(selft), ", which does not "
                     "fit a field of type ", TypeStr(ft)));
    // An `in pool` self is the value's own offset in the pool, so unlike a
    // self-relative one it only means anything where the literal is being
    // built: inside that pool.
    Roots poolroot;
    if (ft->ref->pool) poolroot.Set(ft->ref->pool, true);
    if (ft->ref->pool && !RelativeDestination(poolroot, curdst, n, true))
        Error(n, cat("self initializes ", TypeStr(ft), " only in a literal being built "
                     "inside ", ft->ref->pool->name, " (a push, an append, an alloc, or an "
                     "element store), since it stores the value's own offset in it (§3.9)"));
    if (ft->ref->pool && curdst.fill)
        Error(n, cat("self cannot initialize ", TypeStr(ft), " in a .resize fill value, which "
                     "is built once and copied into every slot the resize adds, while self "
                     "stores the value's own offset in ", ft->ref->pool->name, " (§3.9)"));
    // A resizable pointee needs a header the offset cannot carry; the root
    // rule keeps every other relative reference away from one, but a
    // self-reference satisfies that rule by construction.
    if (ClassOf(selft) == SC_RESIZABLE)
        Error(n, cat("self cannot be stored relative: ", TypeStr(selft),
                     " is resizable, and a relative reference is an offset alone (§3.9)"));
    n->exprtype = ft;
}

// ------------------------------------------------------------------
// Statements.

inline void TypeCheck::CheckStmts(Block *b) {
    // The parser lost a statement here (Block::brokenat), which it reported:
    // what the block holds from there on was not what the program meant,
    // and the body ends silently.
    auto lost = [&](size_t i) { return (int)i == b->brokenat; };
    for (size_t i = 0; i < b->stmts.size(); i++) {
        if (!reachable) {
            b->stmts.resize(i);
            break;
        }
        if (lost(i)) throw Abandoned {};
        blockpos.back().idx = i;
        if (auto cf = Is<ConstFor>(b->stmts[i])) b->stmts[i] = ExpandStatements(cf);
        if (auto ci = Is<ConstIf>(b->stmts[i])) b->stmts[i] = ExpandSelection(ci);
        if (auto ca = Is<ConstAssert>(b->stmts[i])) b->stmts[i] = ExpandAssertion(ca);
        CheckStmt(b->stmts[i]);
    }
    if (lost(b->stmts.size())) throw Abandoned {};
    // Drop the unreachable suffix (including the tail), so later passes never
    // see unchecked nodes. Function bodies are specialization clones; unknown
    // recursive calls may return, so only proven exits can prune them.
    if (!reachable) b->tail = nullptr;
    blockpos.back().idx = b->stmts.size();
}

// Every nested function a syntactic mention can name, in the same order
// as the lookup. Collect these once per walk: scanning the open blocks for
// declarations on every identifier made even a function without nested
// declarations take quadratic time.
inline vector<SFunction *> TypeCheck::MentionSearchFunctions() {
    vector<SFunction *> functions;
    for (auto &[si, sf] : localfns) functions.push_back(sf);
    for (auto &bp : blockpos)
        for (auto st : bp.block->stmts)
            if (auto fd = Is<FnDecl>(st)) functions.push_back(fd->sf);
    ForOuterFns((int)frames.size() - 1, [&](const OuterFn &o) {
        functions.push_back(o.sf);
        return false;
    });
    return functions;
}

inline void TypeCheck::BodyMentions::Collect(Node *n) {
    if (!n) return;
    if (auto id = Is<Ident>(n)) names[id->name] = true;
    if (auto fd = Is<FnDecl>(n)) nested.push_back(fd->sf);
    if (auto c = Is<Call>(n))
        if (auto d = Is<Dot>(c->callee)) names.try_emplace(d->name, false);
    n->Children([&](Node *ch) { Collect(ch); });
}

// Whether the code under n names `name`: a variable use, or a nested
// function whose body does, called or passed as a static function argument
// (§7.6). Syntactic, so a shadowing declaration counts too, which only errs
// on the safe side.
inline bool TypeCheck::MentionsName(Node *n, string_view name, set<SFunction *> &seen,
                                    optional<vector<SFunction *>> &functions, bool cached) {
    if (!n) return false;
    // Type checking rewrites specialization clones, so the source body's
    // syntactic names stay valid. Resolve them in the current walk's scope
    // and visit nested declarations by identity even if shadowed.
    auto search = [&](auto &&self, SFunction *sf) -> bool {
        auto [it, fresh] = bodymentions.try_emplace(sf);
        auto &body = it->second;
        if (fresh) body.Collect(sf->body);
        auto id = body.names.find(name);
        if (id != body.names.end() && id->second) return true;
        for (auto sub : body.nested)
            if (sub->body && seen.insert(sub).second && self(self, sub)) return true;
        if (body.names.empty()) return false;
        if (!functions) functions = MentionSearchFunctions();
        for (auto sub : *functions)
            if (sub->body && body.names.count(sub->name) && seen.insert(sub).second &&
                self(self, sub)) return true;
        return false;
    };
    auto follow = [&](SFunction *sf) {
        if (!sf->body || !seen.insert(sf).second) return false;
        if (!cached) return MentionsName(sf->body, name, seen, functions, false);
#ifndef NDEBUG
        auto visited = seen;
        auto expected = MentionsName(sf->body, name, visited, functions, false);
        auto hit = search(search, sf);
        assert(hit == expected);
        // A miss leaves seen for later statements. A hit can stop anywhere.
        assert(hit || seen == visited);
        return hit;
#else
        return search(search, sf);
#endif
    };
    auto localfn = [&](string_view fname) {
        if (!functions) functions = MentionSearchFunctions();
        for (auto sf : *functions)
            if (sf->name == fname && follow(sf)) return true;
        return false;
    };
    if (auto id = Is<Ident>(n)) {
        if (id->name == name || localfn(id->name)) return true;
    }
    if (auto fd = Is<FnDecl>(n); fd && follow(fd->sf)) return true;
    if (auto c = Is<Call>(n)) {
        if (auto d = Is<Dot>(c->callee); d && localfn(d->name)) return true;
    }
    auto hit = false;
    n->Children([&](Node *ch) { hit = hit || MentionsName(ch, name, seen, functions, cached); });
    return hit;
}

// Whether the code under n has a `continue` (or, when `wantbreak` is set, a
// `break`) that leaves it: one not inside an enclosing loop's (or `block`'s)
// body under n, nor in a nested function or a function value.
inline bool TypeCheck::EscapingContinue(Node *n) {
    if (!n || Is<FnDecl>(n) || Is<FunVal>(n)) return false;
    if (Is<Continue>(n)) return true;
    Node *body = nullptr;
    if (auto w = Is<While>(n)) body = w->body;
    else if (auto l = Is<LoopExpr>(n)) body = l->body;
    else if (auto fl = Is<ForLoop>(n)) body = fl->body;
    auto hit = false;
    n->Children([&](Node *ch) { hit = hit || (ch != body && EscapingContinue(ch)); });
    return hit;
}

static bool EscapingBreak(Node *n) {
    if (!n || Is<FnDecl>(n) || Is<FunVal>(n)) return false;
    if (Is<Break>(n)) return true;
    Node *body = nullptr;
    if (auto w = Is<While>(n)) body = w->body;
    else if (auto l = Is<LoopExpr>(n)) body = l->body;
    else if (auto fl = Is<ForLoop>(n)) body = fl->body;
    else if (auto eb = Is<EarlyBlock>(n)) body = eb->body;
    auto hit = false;
    n->Children([&](Node *ch) { hit = hit || (ch != body && EscapingBreak(ch)); });
    return hit;
}

// Whether the rest of the statement being checked (LaterOperands) may take a
// reference or slice out of v: it names v other than to read a field path
// whose value holds none, itself or in a nested function it calls. Syntactic,
// as UsedAfter is: a field path is resolved by name against v's type. A root
// struct's field has no name of its own, so what is asked is whether its
// owner is named other than to read another field.
inline bool TypeCheck::ExposedLater(VarDef *v) {
    string_view field;
    if (v->componentowner && v->type) {
        field = GetStructInst(v->componentbase)->st->fields[v->componentfield].name;
        v = v->componentowner;
    }
    optional<vector<SFunction *>> functions;
    auto vframe = FrameOfScope(Depth(v) - 1);
    // Whether the field path `n` reads starting at v exposes it; nothing
    // where n is no such path.
    auto pathexposes = [&](Node *n) -> optional<bool> {
        vector<string_view> names;
        while (auto d = Is<Dot>(n)) {
            names.push_back(d->name);
            n = d->obj;
        }
        auto id = Is<Ident>(n);
        if (!id || id->name != v->name || names.empty() || !v->type) return nullopt;
        if (!field.empty() && names.back() != field) return false;
        auto t = v->type;
        if (t->kind == TY_REF) t = t->ref->sub;
        for (auto i = names.size(); i-- > 0;) {
            if (t->kind != TY_STRUCT) return nullopt;
            auto inst = GetStructInst(t);
            TypeExpr *ft = nullptr;
            for (size_t k = 0; k < inst->st->fields.size() && k < inst->ftypes.size(); k++)
                if (inst->st->fields[k].name == names[i]) ft = inst->ftypes[k];
            if (!ft) return nullopt;
            t = ft;
        }
        return HoldsPlainRef(t);
    };
    function<bool(Node *)> exposes = [&](Node *n) -> bool {
        set<SFunction *> seen;
        if (!n || !MentionsName(n, v->name, seen, functions)) return false;
        if (auto p = pathexposes(n)) return *p;
        if (Is<Ident>(n)) return true;
        // A mention by a nested function the node calls, not by its operands.
        auto inchild = false, any = false;
        n->Children([&](Node *ch) {
            set<SFunction *> s;
            if (!MentionsName(ch, v->name, s, functions)) return;
            inchild = true;
            any = any || exposes(ch);
        });
        return any || !inchild;
    };
    auto exposed = false;
    LaterOperands([&](Node *n, int fi) {
        exposed = exposed || (NamesFrame(fi, vframe) && exposes(n));
    });
    return exposed;
}

// Whether variable v can be read again after the shrink being checked
// (§5.1): in the rest of its statement, later in an open block at or
// inside v's scope, or anywhere in a loop that contains this point and
// that v was declared outside of, whose next iteration runs the earlier
// part of the body again; so too anywhere in the body of a function value
// being run that v was declared outside of, which the function running it
// may call again. Only code of v's own frame, or of one nested in it, can
// name v: the same name in another frame -- the function running a function
// value's body, a callee checked inside its caller's check -- is another
// variable. Where a statement of the shrink's own block after the shrink's
// statement is a `return` or a `break`, and nothing up to it is a `continue`
// that could lead back into a loop, what that exit leaves is not run again
// from the shrink: the rest of that block and its tail, and for a `return`
// everything else of this frame's body, for a `break` everything inside the
// loop or `block` it ends, that loop's next iteration included.
inline bool TypeCheck::UsedAfter(VarDef *v) {
    // Components have no source identifier of their own. A later use of
    // their owner conservatively keeps the component's stored views live.
    if (v->componentowner && v->type) v = v->componentowner;
    optional<vector<SFunction *>> functions;
    set<SFunction *> seen;
    auto vframe = FrameOfScope(Depth(v) - 1);
    auto mentions = [&](Node *n, int fi) {
        if (NamesFrame(fi, vframe) && MentionsName(n, v->name, seen, functions)) return true;
        auto checkenv = [&](FnSpec *env) {
            for (; env; env = env->lexparent) {
                for (auto &[fname, fb] : env->fnvals) {
                    if (!NamesFrame(LexFrame(fb), vframe)) continue;
                    set<SFunction *> fseen;
                    if (!MentionsName(n, fname, fseen, functions)) continue;
                    if (fb.fv && MentionsName(fb.fv->body, v->name, seen, functions)) return true;
                    if (fb.named && fb.named->body && seen.insert(fb.named).second &&
                        MentionsName(fb.named->body, v->name, seen, functions))
                        return true;
                    if (fb.set)
                        for (auto sf : *fb.set)
                            if (sf->body && seen.insert(sf).second &&
                                MentionsName(sf->body, v->name, seen, functions))
                                return true;
                }
            }
            return false;
        };
        return checkenv(frames[fi].lexspec) ||
               (frames[fi].spec != frames[fi].lexspec && checkenv(frames[fi].spec));
    };
    auto later = false;
    LaterOperands([&](Node *n, int fi) { later = later || mentions(n, fi); });
    if (later) return true;
    // The scopes the exit leaves, from `cut` on, and the statement it is in
    // the innermost block (its stmts.size() for the tail).
    auto cut = (int)scopes.size();
    auto exitat = SIZE_MAX;
    if (!blockpos.empty()) {
        auto &bp = blockpos.back();
        auto &stmts = bp.block->stmts;
        auto frameidx = (int)frames.size() - 1;
        if (bp.scopeidx == (int)scopes.size() - 1 && FrameOfScope(bp.scopeidx) == frameidx &&
            bp.idx < stmts.size() && !EscapingContinue(stmts[bp.idx])) {
            auto mincut = EscapingBreak(stmts[bp.idx]) ? FindBreakScope(false) : 0;
            for (auto i = bp.idx + 1; mincut >= 0 && i <= stmts.size(); i++) {
                auto s = i < stmts.size() ? stmts[i] : bp.block->tail;
                if (!s || EscapingContinue(s)) break;
                auto to = Is<Return>(s) ? frames[frameidx].scopebase
                          : Is<Break>(s) ? FindBreakScope(false)
                                         : -1;
                if (to < 0) {
                    if (EscapingBreak(s)) {
                        auto bto = FindBreakScope(false);
                        mincut = bto < 0 ? -1 : max(mincut, bto);
                    }
                    continue;
                }
                cut = max(to, mincut);
                exitat = i;
                break;
            }
        }
    }
    for (auto i = 0; i < (int)scopes.size() && i < cut; i++) {
        if (scopes[i].kind != SK_LOOP) continue;
        // A `for` binding is rebound by the loop itself at every iteration,
        // from what it counts with in a coroutine's body.
        if (auto fl = Is<ForLoop>(scopes[i].node);
            fl && (fl->vdef == v || fl->idxdef == v || fl->coroctr == v || fl->coroend == v ||
                   fl->coroindex == v))
            return true;
        if (Depth(v) <= i && scopes[i].node && mentions(scopes[i].node, FrameOfScope(i)))
            return true;
    }
    for (auto &bp : blockpos) {
        if (bp.scopeidx < Depth(v) - 1) continue;
        auto fi = FrameOfScope(bp.scopeidx);
        auto &fr = frames[fi];
        auto &stmts = bp.block->stmts;
        // Deferred bodies registered earlier in an open block run when that
        // block exits, after the shrink (§6.6).
        for (size_t j = 0; j < bp.idx && j < stmts.size(); j++)
            if (auto d = Is<Defer>(stmts[j]); d && mentions(d->body, fi)) return true;
        // A function value's body, whole.
        if (fr.isfunval && !fr.isdefault && bp.scopeidx == fr.scopebase &&
            Depth(v) - 1 < bp.scopeidx && mentions(bp.block, fi))
            return true;
        auto exits = &bp == &blockpos.back() && exitat != SIZE_MAX;
        if (bp.scopeidx >= cut && !exits) continue;
        auto end = exits ? min(exitat + 1, stmts.size()) : stmts.size();
        for (auto i = bp.idx + 1; i < end; i++)
            if (mentions(stmts[i], fi)) return true;
        if ((!exits || exitat == stmts.size()) && bp.idx < stmts.size() && bp.block->tail &&
            mentions(bp.block->tail, fi))
            return true;
    }
    return false;
}

// The array being shrunk does not affect the syntactic liveness result.
// A call replay can share it among its hits, never across program points.
inline bool TypeCheck::UsedAfter(VarDef *v, UsedAfterCache *cache) {
    if (!cache) return UsedAfter(v);
    auto [it, inserted] = cache->try_emplace(v, false);
    if (inserted) it->second = UsedAfter(v);
    return it->second;
}

inline void TypeCheck::CheckStmt(Node *n) {
    // A statement's start is where a body's check can begin: the frames met
    // since the last are laid out here, before any question about them. Not
    // inside a layout check, which lays out only the frames its own body
    // asks about: another coroutine's, begun there, would find the frame
    // being laid out unfinished, and a call of it would read as a cycle.
    if (globalsdone && !layoutdepth && !pendingframes.empty()) SettlePending();
    DestScope ds(*this, Dest {});
    ast.CheckCancel();
    // A statement inside a returned value's block is no part of that value:
    // the function's locals outlive it.
    FlagScope rs(inreturn, false);
    NodeScope ns(*this, n);
    auto fresh = cur.linearfresh.size();
    if (auto vd = Is<VarDecl>(n)) CheckVarDecl(vd, false);
    else if (auto a = Is<Assign>(n)) CheckAssign(a);
    else if (auto x = Is<IncDec>(n)) CheckIncDec(x);
    else if (auto fd = Is<FnDecl>(n)) DeclareLocalFn(fd);
    else if (auto d = Is<Defer>(n)) CheckDefer(d);
    else CheckStmtExpr(n);
    NoLinearDropped(fresh);
}

}  // namespace goose
