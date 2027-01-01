// Goose compiler — the typechecker's flow (definitions of TypeCheck members,
// typecheck.h): scopes, variables and their bindings, flow state (definite
// assignment and optional narrowing, merged at joins), the control
// constructs (§6.4, §6.5, §8.1), and statements (§4.4, §3.8).
#pragma once

namespace goose {

// ------------------------------------------------------------------
// Scopes, variables, and flow state (definite assignment + optional
// narrowing, merged at control-flow joins).

inline void TypeCheck::PushScope(int kind, Node *node) {
    Scope s;
    s.kind = kind;
    s.serial = ++scopeserial;
    s.varbase = (int)vars.size();
    s.fnbase = (int)localfns.size();
    s.node = node;
    scopes.push_back(s);
}

inline void TypeCheck::PopScope() {
    // Insert guards from the last declaration back, keeping the earlier
    // statement positions valid. Checking a guard opens scopes of its own.
    while (!scopes.back().pendingguards.empty()) {
        auto p = scopes.back().pendingguards.back();
        scopes.back().pendingguards.pop_back();
        if (!HoldsLinear(p.var->type)) continue;
        BlockScope bs(*this, p.block);
        blockpos.back().idx = p.idx;
        auto count = p.block->stmts.size();
        GuardLinearArrays(p.decl, p.var);
        if (p.block->stmts.size() != count) {
            // The statement pass has gone by, possibly ending in a return.
            // The guard runs on that exit too.
            FlagScope live(reachable, true);
            blockpos.back().idx++;
            CheckStmt(p.block->stmts[p.idx + 1]);
        }
    }
    auto &s = scopes.back();
    LinearScopeEnd(s, (int)scopes.size() - 1);
    RunDeferKills((int)scopes.size() - 1);
    for (auto i = s.varbase; i < (int)vars.size(); i++) CheckArrayInferred(vars[i]);
    vars.resize(s.varbase);
    localfns.resize(s.fnbase);
    scopes.pop_back();
}

// A grow-shrink array anywhere in a value of type t: the array itself, or
// the tail of a struct or of a variant type's payload (elements are never
// resizable, §3.3). An enum's payloads are left out: a resizable ADT's are
// never bound by reference (§8.1), so no reference reaches into one.
inline bool TypeCheck::ContainsGrowShrink(TypeExpr *t) {
    switch (t->kind) {
        case TY_ARRAY: return t->arr->akind == A_GROWSHRINK;
        case TY_STRUCT: case TY_VARIANT:
            if (ClassOf(t) == SC_ROOT) return false; // Components own their arrays separately.
            return AnyField(t, [&](TypeExpr *ft) { return ContainsGrowShrink(ft); });
        default: return false;
    }
}

// The resizable array a value of type t holds: t itself, or the tail of a
// struct or of a variable ADT's payload (§3.4); null if there is none.
inline TypeExpr *TypeCheck::ResizableArrayIn(TypeExpr *t) {
    if (ClassOf(t) != SC_RESIZABLE) return nullptr;
    if (t->kind == TY_ARRAY) return t;
    TypeExpr *arr = nullptr;
    AnyField(t, [&](TypeExpr *ft) { return (arr = ResizableArrayIn(ft)) != nullptr; });
    return arr;
}

// Whether references rooted at r may point into a grow-shrink array
// (§5.2): r holds one, or stands for a call-site root that does.
inline bool TypeCheck::IsGrowShrinkRoot(VarDef *r) {
    return r && (r->growshrink || (r->type && ContainsGrowShrink(r->type)));
}

// The element types of the grow-shrink arrays a value of type t holds by
// value, where ContainsGrowShrink finds them.
inline void TypeCheck::GrowShrinkElems(TypeExpr *t, vector<TypeExpr *> &out) {
    switch (t->kind) {
        case TY_ARRAY:
            if (t->arr->akind == A_GROWSHRINK) out.push_back(t->arr->sub);
            else GrowShrinkElems(t->arr->sub, out);
            return;
        case TY_STRUCT: case TY_VARIANT:
            EachField(t, [&](TypeExpr *ft) { GrowShrinkElems(ft, out); });
            return;
        default: return;
    }
}

// Whether a grow-shrink array inside a value of type t can hold an `of`
// by value: the storage a reference to `of` rooted at that value could
// point into and a shrink could then reuse.
inline bool TypeCheck::GrowShrinkContains(TypeExpr *t, TypeExpr *of) {
    vector<TypeExpr *> elems;
    GrowShrinkElems(t, elems);
    for (auto e : elems)
        if (CanContain(e, of)) return true;
    return false;
}

// Whether a reference to `of` rooted at r may point into a grow-shrink
// array (§5.2): r holds one, or stands for a caller's root that does, and
// that array's elements can contain an `of`. A slice key read back out of
// a dictionary's slots points into text the caller keeps, never into the
// slots themselves, so it is not the kind of reference the rule is about.
inline bool TypeCheck::GrowShrinkCanHold(VarDef *r, TypeExpr *of) {
    if (!IsGrowShrinkRoot(r)) return false;
    if (!of) return true;
    if (r->type) return GrowShrinkContains(r->type, of);
    // A parameter's class answers for every call site its body serves by
    // what the key fixed (VarDef::gselems); one whose array is not its
    // root's own (VarDef::gsvia), or any other root without a type, is
    // storage this frame cannot see: assume it can hold anything.
    if (r->gsvia || r->gselems.empty()) return true;
    for (auto e : r->gselems)
        if (CanContain(e, of)) return true;
    return false;
}

// Whether a reference to `of`, or a byte view, that the inexact root r only
// bounds may point into a grow-shrink array in what r's references lead to
// (BoundReach): one whose elements can contain an `of`, or one a byte view
// can cover.
inline bool TypeCheck::BoundReachesGrowShrink(VarDef *r, TypeExpr *of, bool byteview) {
    vector<TypeExpr *> reach;
    BoundReach(r, reach);
    for (auto t : reach)
        if ((of && GrowShrinkContains(t, of)) || (byteview && ContainsGrowShrink(t) && Viewable(t)))
            return true;
    return false;
}

// Whether the reference or slice v of type t rooted at root, or for a holder
// any reference it holds, may point into a grow-shrink array by what the
// root holds: what §5.2 keeps out of every field, element and global.
inline bool TypeCheck::IntoGrowShrink(const Prov &v, VarDef *root, TypeExpr *t, bool holder) {
    vector<TypeExpr *> pointees;
    if (holder) RefPointees(t, pointees); else pointees.push_back(PointeeOf(t));
    auto intogs = v.byteview && IsGrowShrinkRoot(root) && MayBeViewed(root);
    for (auto pt : pointees) intogs |= GrowShrinkCanHold(root, pt);
    return intogs;
}

// A grow-shrink array a reference or slice of type t with provenance p may
// point into, or null: one held by any root the value may have -- a
// branch's, a rebind's, a call's -- or, where the root only bounds the
// value, one it leads to (`reach` says so), where it was not loaded out of a
// slot, since what was never points into one (RootAlt::slotread), or, for a
// reference to a slice, one that slice may point into. A byte view counts
// the arrays a bound leads to only where no slot held it (Prov::freshview).
inline VarDef *TypeCheck::GrowShrinkTaint(const Prov &p, TypeExpr *t, bool *reach) {
    if (!t || !IsRefOrSlice(t)) return nullptr;
    for (auto &a : p.alts) {
        if (a.slotread) continue;
        if (IntoGrowShrink(p, a.root, t, false)) return a.root;
        if (!a.exact && BoundReachesGrowShrink(a.root, PointeeOf(t), p.freshview)) {
            if (reach) *reach = true;
            return a.root;
        }
    }
    if (t->kind == TY_REF && t->ref->sub->kind == TY_SLICE)
        return GrowShrinkTaint(SlotView(p, t->ref->sub), t->ref->sub, reach);
    return nullptr;
}

// What the store rule (§5.2) checks v, pointing at `roots`, against: a
// grow-shrink array it may point into, or for a holder one a reference it
// holds may. A holder's references were each checked where they were stored,
// so what a root that only bounds them leads to says nothing more, and those
// of one read out of a field or an element lie there still.
inline VarDef *TypeCheck::StoredIntoGrowShrink(const Val &v, const Roots &roots, TypeExpr *t,
                                               bool holder, bool *reach) {
    if (holder) {
        for (auto &a : roots.alts)
            if (!a.slotread && IntoGrowShrink(v, a.root, t, true)) return a.root;
        return nullptr;
    }
    auto p = Prov(v);
    p.TakeAlts(roots);
    return GrowShrinkTaint(p, t, reach);
}

// Why a reference rooted at root, or a holder of one, is never stored: it
// may point into a grow-shrink array (§5.2), or it is a back edge's result,
// which may point anywhere, as may a parameter whose class stands for one.
// `may`: root is not the reference's own but what it may point into as well
// (Prov::intogs), a parameter's class or the parameter where the argument
// may. `reach`: root only bounds the reference, and the array is one root
// leads to (GrowShrinkTaint).
inline string TypeCheck::NeverStoredError(VarDef *root, bool may, bool reach) {
    auto stored = ": such a reference lives in a variable, is passed down or returned, and "
                  "is never stored (§5.2)";
    if (reach)
        return cat("storing a reference that may point into a grow-shrink array ",
                   ReachedThroughStr(root), stored);
    if (may && (!root->type || IsRefOrSlice(root->type)))
        return cat("storing a reference that may point into a grow-shrink array, as ",
                   root->name, " may", stored);
    return cat("storing a reference ", may ? "that may point " : "", "into ", root->name,
               ", which holds a grow-shrink array", stored);
}

// "reached through p's references": where the grow-shrink array a root that
// only bounds a reference leads to is, as a diagnostic names it; for a
// parameter's class, the caller's storage behind the parameter.
inline string TypeCheck::ReachedThroughStr(VarDef *root) {
    return root->type ? cat("reached through ", root->name, "'s references")
                      : cat("reached through the caller's storage behind ", root->name);
}

// Whether a byte view could ever cover this root's storage: bytes_of views
// only image-safe elements, so a container of slices or references (a list
// of strings, say) is never viewed, whatever its element type looks like. A
// parameter class root has no type: it stands for every call site its
// specialization serves, not only the one recorded in classfrom, so it may
// always be viewed.
inline bool TypeCheck::MayBeViewed(VarDef *r) {
    if (!r || !r->type || IsRefOrSlice(r->type)) return true;
    return Viewable(LoadType(r->type));
}

inline bool TypeCheck::Viewable(TypeExpr *t) {
    if (t->kind == TY_ARRAY) {
        string why;
        return ImageSafe(t->arr->sub, why) || Viewable(t->arr->sub);
    }
    return AnyField(t, [&](TypeExpr *ft) { return Viewable(ft); });
}

// Whether the reference or slice variable v may point into the array at
// `root`, which a shrink of that array is checked against (§5.1, §5.2): it
// is bound there; or a root of its only bounds the pointee's lifetime, at
// or below that depth; or a binding its record does not show may have put
// it there (RefMayRetarget). For a grow-only array (`growonly`, of type
// `bound` where root only bounds it), a view the storage of a parameter's
// class held leads where that storage's views do (ClassReadMayPointInto),
// but for a `var`, as HeldRefsMayPointInto takes one.
inline bool TypeCheck::RefMayPointInto(VarDef *v, VarDef *root, bool growonly, TypeExpr *bound) {
    if (v->refrootknown) {
        for (auto &a : v->ref.alts) {
            if (DifferentComponents(a.root, a.exact || a.projected, root, !bound)) continue;
            if (growonly && a.classread && !v->isvar) {
                if (ClassReadMayPointInto(a.root, root, bound)) return true;
                continue;
            }
            if (a.root == root || (!a.exact && Depth(a.root) >= Depth(root))) return true;
        }
    }
    return RefMayRetarget(v, root);
}

// Whether a view the storage of parameter class cls held (RootAlt::
// classread) may point into, or lead to, what a shrink of the grow-only
// array at root frees, of type `bound` where root only bounds it: where the
// activation's own stores into that storage say (HolderMayPointInto), the
// stores its callers made there being theirs to judge (NoteLiveViews). What
// a rendering walks in place (`inplace`) follows a reference to a whole
// resizable value into it.
inline bool TypeCheck::ClassReadMayPointInto(VarDef *cls, VarDef *root, TypeExpr *bound,
                                             bool inplace) {
    auto arrtype = ShrunkType(root, bound);
    Line where;
    PathsScope ps(*this, inplace);
    return HolderMayPointInto(cls, root, arrtype, LiveEventBase(cls), &where);
}

// Whether a binding of v that its record does not show may point into the
// array at `root`: v is a `var` bound at that depth, which a same-depth
// rebind could since have retargeted (§9.2), or it is not bound yet and may
// commit to any array at its depth or outside -- unless this is a discovery
// pass of a loop, whose next pass sees the binding (CheckLoopPasses).
inline bool TypeCheck::RefMayRetarget(VarDef *v, VarDef *root) {
    if (!v->refrootknown) return !UnboundIsBottom() && Depth(v) >= Depth(root);
    return v->isvar && Depth(v->ref.Root()) == Depth(root);
}

// Whether a reference or slice of type t loaded out of a field, an element
// or a global is a slot read (Prov::slotread): anything but a relative
// reference, which points within the array that holds it, a grow-shrink one
// included.
inline bool TypeCheck::SlotReadable(TypeExpr *t) {
    return t->kind == TY_SLICE || (t->kind == TY_REF && t->ref->lenstorage < 0);
}

// Whether the references a reference's pointee holds -- the slice in the
// slot a `T[:]&` names, those in the holder an `S&` names -- or, for a
// grow-only array (§5.1), those in the elements a slice views, may point
// into what a shrink at root frees (§5.1, §5.2), which the pointee's own
// type says nothing about. v is the reference or slice variable, if the
// value is one, and p its provenance. A grow-shrink array's views are never
// stored (§3.5 rule 3), so for one a slice's elements hold none.
//
// A reference to a holder is rooted at the holder, whose store record says
// what it holds, as it does for the holder itself, and a slice at the array
// whose elements it views; a global holder is judged with the globals, and
// a parameter's class, the caller's holder or array, by what the activation
// stored there, the callers judging the rest (NoteLiveViews). One to a
// slice is rooted at the slot holding the slice, a slice variable's own
// binding saying where that points (SlotView), as the variable a parameter's
// class with a view has for the caller's slot does, which every store into
// it joins (VarDef::heldslice), and says for a slice of holders which
// elements it views. A slice variable may since have been rebound at its
// root's depth, and a slice into a grow-only array stored into it through a
// reference, with anything at that depth or outside it; there, as behind a
// `var` reference or slice, an inexact one or any other parameter's class,
// which stands for a slot of the caller's, the root only bounds the array.
inline bool TypeCheck::HeldRefsMayPointInto(VarDef *v, const Prov &p, TypeExpr *t,
                                            VarDef *root, TypeExpr *bound, bool growonly) {
    auto slice = t->kind == TY_SLICE;
    auto sub = slice ? t->sub : t->ref->sub;
    // A slice variable, or the one a parameter's class with a view has for
    // the caller's slot, which every store into that slot joins while the
    // body runs (VarDef::heldslice). The elements a slice views lie in an
    // array, never in one of those.
    auto slotof = [&](VarDef *r) -> VarDef * {
        if (slice) return nullptr;
        if (r && !r->type && sub->kind == TY_SLICE) return r->heldslice;
        return IsBoundVar(r) ? r : nullptr;
    };
    auto byteview = p.byteview || p.Any([&](const RootAlt &a) {
        auto slot = slotof(a.root);
        return ByteViewIn(a.root) || (slot && slot->ref.byteview);
    });
    // A grow-only array's views may be stored anywhere, so they may lie as
    // many references further on as the pointee's type leads.
    vector<TypeExpr *> pointees;
    if (growonly) ReachedThroughRefs(sub, pointees);
    else RefPointees(sub, pointees);
    // Those are all the references the pointee leads to, so a view derived
    // from one lies in a slot of one of those types too. A reference to a
    // whole resizable value is the path to it, which no array's elements
    // hold (§3.3): it is left valid by the shrink, and leads into the array
    // only through the views derived from it (but where pathslive).
    auto freed = false;
    for (auto pt : pointees)
        freed = freed || ((pathslive || ClassOf(pt) != SC_RESIZABLE) &&
                          (ShrinkMayFree(root, bound, growonly, pt, byteview && IsU8(pt)) ||
                           PathToOwner(pt, root)));
    if (!freed) return false;
    if (v && !v->refrootknown) return !UnboundIsBottom() && Depth(v) >= Depth(root);
    for (auto &a : p.alts) {
        auto r = a.root;
        auto slot = slotof(r);
        // What a view the storage of a parameter's class held leads to is
        // where that storage's views lead (RootAlt::classread).
        if (growonly && a.classread && !(v && v->isvar)) {
            if (ClassReadMayPointInto(r, root, bound)) return true;
            continue;
        }
        auto holder = growonly && (slice || sub->kind != TY_SLICE) && r && !r->isglobal &&
                      a.exact && (r->type || IsClassRoot(r)) && !slot && !(v && v->isvar);
        // Where kills emptied every slot of the pointee a view into the array
        // could lie in, the stores since are all it holds: a view derived
        // from a path it keeps, the one to the array shrunk included, would
        // have been stored since, unrecorded, which ends the kill (Kill).
        size_t since = 0;
        auto emptied = holder && !slice && v && !pathslive &&
                       KilledFor(r, v, sub, ShrunkType(root, bound), since);
        // A reference to the storage that shrinks, the path to the array
        // included, leads to what the stores into that storage put there,
        // which its record says as for any other holder.
        if (r == root && (!holder || slice || bound) && !emptied) return true;
        if (growonly && (slice || sub->kind != TY_SLICE)) {
            // A global holder, or static data, holds views of globals only,
            // and a shrink of a global judges what every global holds
            // (CheckGlobalShrinks).
            if (!r || r->isglobal) continue;
            // A holder named exactly holds what its record says, and so
            // does a parameter's class -- the caller's holder, or the
            // caller's array whose elements a slice views -- of what the
            // activation stored there: what the callers did they judge,
            // from the pair NoteLiveViews keeps (LiveShrink::contents).
            if (holder) {
                auto arrtype = ShrunkType(root, bound);
                Line where;
                auto from = LiveEventBase(r);
                if (emptied) from = std::max(from, since);
                if (HolderMayPointInto(r, root, arrtype, from, &where)) return true;
                continue;
            }
        }
        // Every store into the slot of a parameter's class with a view joins
        // the variable standing for its slice, a grow-only array's views
        // included, so that says where it points, and, where its elements
        // hold references, where those may.
        if (r && !r->type && a.exact && slot) {
            if (RefMayPointInto(slot, root) || (v && v->isvar && Depth(r) >= Depth(root)))
                return true;
            if (growonly && HoldsPlainRef(sub->sub) &&
                HeldRefsMayPointInto(slot, slot->ref, slot->type, root, bound, growonly))
                return true;
            continue;
        }
        if (growonly || !a.exact || (r && !r->type && sub->kind == TY_SLICE)) {
            if (Depth(r) >= Depth(root)) return true;
            continue;
        }
        if (slot) {
            if (RefMayPointInto(slot, root) || (v && v->isvar && Depth(slot) >= Depth(root)))
                return true;
            continue;
        }
        // A parameter's class is one array in the body; only rebinding the
        // parameter moves it.
        if (r && !r->type && !IsTemp(r)) {
            if (v && v->isvar && Depth(r) == Depth(root)) return true;
            continue;
        }
        if (Depth(r) == Depth(root)) return true;
    }
    return false;
}

// The slice a load through a reference to one sees. The reference is rooted
// where the slice variable, field or element holding it lives, whether it
// bound that slot by reference (§4.1) or was taken with an explicit `&`
// (§3.8): a variable's own binding says where its slice points, as does the
// variable a parameter's class with a view has for the caller's slot
// (VarDef::heldslice), and the stores into a container only bound it, as the
// caller's slot behind any other parameter's class does, a temporary's
// behind its root, and an inexact root the slot. A slice variable's binding
// says whether its slice is a slot read (RootAlt::slotread), and one a
// container holds is, lying in a field or an element; what the reference was
// says nothing. Nor is the container a reference was read out of where its
// slice lies: only a slot the reference names exactly is the container the
// slice is read out of (RootAlt::from).
//
// The slice is as writable as the reference, a slice variable's binding or
// a view's, and the slice's own type allow (§9.5). Where no variable says --
// behind a parameter's class without a view, an inexact root, a read-back --
// the reference says it all: a writable one is only ever made to a slot
// whose slice is writable or typed `const` (CheckRefOf, AutoRef), and a
// slice a field or an element holds is as writable as the slot's type says.
inline Prov TypeCheck::SlotView(const Prov &p, TypeExpr *slice) {
    Prov out = p;
    out.alts.clear();
    if (slice->cq) out.writable = false;
    for (auto &a : p.alts) {
        auto r = a.root;
        if (!r || !a.exact) {
            out.Add({ r, a.exact, nullptr, false });
            continue;
        }
        if (auto h = r->type ? nullptr : r->heldslice) {
            // A body nested in the one the view is of reads it outside its
            // activation (FnSpec::envreads).
            NoteEnvRead(h);
            out.Add(h->ref);
            out.writable = out.writable && h->ref.writable;
            out.byteview = out.byteview || h->ref.byteview;
            out.freshview = out.freshview || h->ref.freshview;
            continue;
        }
        // A root struct's field has a variable of its own (RootComponent),
        // which is never bound: what was stored in the field says where its
        // slice points, as it does for any other field.
        if (IsBoundVar(r)) {
            NoteEnvRead(r);
            auto v = RefProvOf(r);
            out.Add(v);
            out.writable = out.writable && v.writable;
            out.byteview = out.byteview || v.byteview;
            out.freshview = out.freshview || v.freshview;
            continue;
        }
        if (!r->type) {
            out.Add({ r, false, r, false });
            out.byteview = out.byteview || ByteViewIn(r);
            out.freshview = out.freshview || ByteViewIn(r);
            continue;
        }
        LVal lv;
        lv.type = slice;
        lv.SetProv(p);
        lv.Set(r, true);
        lv.isslot = true;
        ReadBackLVal(lv);
        out.Add(lv);
        out.byteview = out.byteview || lv.byteview;
    }
    return out;
}

// Binds a reference variable to where p points. A pool's operations stay
// available through it only where its type carries the freelist (§5.4).
// Bound to places at the classes of an activation only, it is a fact for
// that activation's loops and rounds, as a rebind is (AddBinding).
inline void TypeCheck::BindProv(VarDef *vd, const Prov &p) {
    vd->ref = p;
    vd->ref.reached = nullptr;
    if (!vd->type || !CarriesPool(vd->type)) vd->ref.reusable = 0;
    vd->refrootknown = true;
    auto floor = p.None() ? 0 : (int)scopes.size();
    for (auto &a : p.alts) floor = min(floor, ActivationFloor(a.root));
    NoteFact(vd, floor);
}

// The first non-null binding of a reference variable fixes its provenance.
// Null commits the variable to nothing. A value that points nowhere yet
// (Roots::unknown) binds the variable to nowhere yet: its reads are that,
// and its next binding is its first.
inline void TypeCheck::BindRefProvenance(VarDef *vd, const Val &v) {
    if (v.isnull) return;
    if (v.None()) {
        if (vd->refrootknown && vd->ref.Unknown()) return;   // As it was.
        vd->ref.SetUnknown();
        vd->refrootknown = true;
        NoteFact(vd);
        return;
    }
    BindProv(vd, v);
}

// A global `var` of reference or slice type, but for a self-relative one,
// which holds only null (§3.9): any function may bind it.
inline bool TypeCheck::BoundAnywhere(VarDef *vd) {
    auto t = vd->type;
    return vd->isglobal && vd->isvar && t && IsRefOrSlice(t) &&
           !IsSelfRelRef(t);
}

// Where such a global points, as a read of it in a function's body sees it.
// A function checked after the body may bind it, and the body's check serves
// every later call, so that is not the bindings checked so far but all it
// can be given: the read-back rule's answer for a global container (§9.5),
// since only globals and static data outlive a global. That is each global
// whose storage can hold the pointee, exact where there is one, or the pool
// a relative one names. Like a slot's contents, it is a slot read, the store
// rule keeping every binding of a global out of a grow-shrink array (§5.2,
// FitsAt and CheckBindingRoot), so no global holding one that can hold the
// pointee is among them.
inline Prov TypeCheck::GlobalVarRead(VarDef *vd) {
    auto t = vd->type;
    Prov p = vd->ref;
    p.byteview = p.byteview || ByteViewIn(vd);
    Roots self;
    self.Set(vd, true);
    auto slotread = SlotReadable(t);
    p.TakeAlts(ReadBackRoot(t, self, p.byteview, nullptr, slotread));
    for (auto &a : p.alts) a.slotread = slotread;
    return p;
}

// Where a reference variable's value points, as a read of it sees it: the
// roots it is committed to, and its provenance bits, but for a global `var`
// read in a function's body (GlobalVarRead). A global initializer runs once,
// where the bindings checked so far are all that can have been made. Before
// any binding a variable points nowhere yet in a discovery pass of a loop,
// which a later pass revisits with the binding a rebind further down the
// body gives it (CheckLoopPasses). Otherwise an optional bound only to null
// so far holds null where every binding that can come before the read has
// been checked: a local's anywhere, since a nested function's or a function
// value's body is checked again for a call that finds the variable otherwise
// (FnSpec::envreads) and feeds its own bindings to the loops and cycle
// rounds around it (NoteFact); a global's in the initializers; and a global
// `let`'s, which only its initializer binds. It has no roots there, as the
// literal has none (§9.5). Anything else is the temp sentinel.
inline Prov TypeCheck::RefProvOf(VarDef *vd) {
    if (BoundAnywhere(vd) && CurRealFrame().spec) return GlobalVarRead(vd);
    Prov p = vd->ref;
    if (!vd->refrootknown) {
        if (UnboundIsBottom()) {
            p.SetUnknown();
            return p;
        }
        auto optional = vd->type && vd->type->kind == TY_REF && vd->type->ref->optional;
        auto seen = !vd->isglobal || !vd->isvar || vd->ownerspec == CurRealFrame().spec;
        if (optional && seen) return p;
        p.Set(temproot, false);
    }
    // A global is storage like a field: no binding puts a reference into a
    // grow-shrink array there (FitsAt, CheckBindingRoot).
    if (vd->isglobal && vd->type && SlotReadable(vd->type))
        for (auto &a : p.alts) a.slotread = true;
    if (!vd->refrootknown && vd->type && vd->type->kind == TY_REF && vd->type->ref->optional) {
        auto cands = RootCandidates(LoadType(vd->type->ref->sub), Depth(vd), false,
                                    !vd->type->cq, true);
        if (cands.Any([](const RootAlt &a) { return a.root != nullptr; })) p.alts = cands.alts;
    }
    return p;
}

inline VarDef *TypeCheck::ResetLocal(VarDef *previous) {
    if (!previous) return ast.NewVarDef();
    // Cached nested specializations capture this identity. Recompute its
    // checking state, but retain the capture discovered on an earlier pass,
    // and the marks no pass may lose (a nested function checked once set
    // them for every pass).
    auto captured = previous->captured;
    auto nonneguse = previous->nonneguse, markuse = previous->markuse;
    auto refwrite = previous->refwrite;
    auto slotref = previous->slotref;
    auto constuse = previous->constuse;
    auto constwhat = previous->constwhat;
    auto storedinto = previous->storedinto;
    // The slot of a coroutine's frame it is kept in is the variable's for
    // every check of its declaration (CoroSlot).
    auto coroslot = previous->coroslot;
    auto components = std::move(previous->components);
    for (auto c : components) if (c) ResetLocal(c);
    *previous = VarDef {};
    previous->coroslot = coroslot;
    previous->components = std::move(components);
    previous->captured = captured;
    previous->nonneguse = nonneguse;
    previous->markuse = markuse;
    previous->refwrite = refwrite;
    previous->slotref = slotref;
    previous->constuse = constuse;
    previous->constwhat = constwhat;
    previous->storedinto = storedinto;
    return previous;
}

inline VarDef *TypeCheck::RootComponent(VarDef *owner, TypeExpr *t, int field) {
    t = ast.PlainOf(t); // Qualifiers change access, not storage identity.
    auto si = GetStructInst(t);
    assert(si->st->isroot && owner);
    VarDef *c = nullptr;
    if (IsClassRoot(owner)) {
        for (auto x : owner->components)
            if (x && x->componentfield == field && TypeEq(x->componentbase, t)) return x;
        c = ast.NewVarDef();
        owner->components.push_back(c);
    } else {
        owner->components.resize(si->ftypes.size(), nullptr);
        auto &slot = owner->components[field];
        if (!slot) {
            auto it = namedcomponents.find({ owner, si->st->fields[field].name });
            slot = it == namedcomponents.end() ? ast.NewVarDef() : it->second;
        }
        c = slot;
    }
    c->componentowner = owner;
    c->componentfield = field;
    c->componentbase = t;
    auto ft = si->ftypes[field];
    if (IsClassRoot(owner)) {
        c->poolclass = owner->poolclass;
        c->growshrink = ContainsGrowShrink(ft);
        GrowShrinkElems(ft, c->gselems);
        ReachedThroughRefs(ft, c->classreach);
        vector<TypeExpr *> elems, open;
        ArrayElemsReached(ft, elems, open);
        for (auto e : elems)
            if (ElemArrayPlaces(ft, e) == 1) c->onearray.push_back(e);
    } else c->type = ft;
    // A projection through a holder can be a component of a root the
    // parameter leads to, not a field of the parameter itself (#464).
    auto name = si->st->fields[field].name;
    if (IsClassRoot(owner) &&
        (!owner->classpointee || !TypeEq(ast.PlainOf(owner->classpointee), t)))
        c->name = ast.Intern(cat(si->st->name, ".", name, " reached through ", owner->name));
    else
        c->name = ast.Intern(cat(owner->name, ".", name));
    c->line = owner->line;
    c->depth = owner->depth;
    c->ownerspec = owner->ownerspec;
    c->isglobal = owner->isglobal;
    c->isvar = owner->isvar;
    c->assigned = c->maybeassigned = true;
    // A recursive back edge can record a class use before the body first
    // projects this field. Give the new projection those earlier uses too.
    if (IsClassRoot(owner))
        if (auto it = classuses.find(owner); it != classuses.end()) {
            auto uses = it->second;
            for (auto &u : uses) {
                ClassUse projected;
                projected.roots = ProjectRoots(u.roots, t, field);
                NoteClassUse(c, projected);
            }
        }
    return c;
}

inline Roots TypeCheck::ProjectRoots(const Roots &parents, TypeExpr *t, int field) {
    Roots out;
    out.unknown = parents.unknown;
    for (auto a : parents.alts) {
        if (a.root && (IsClassRoot(a.root) ||
                      (a.root->type && TypeEq(ast.PlainOf(a.root->type), ast.PlainOf(t))))) {
            a.root = RootComponent(a.root, t, field);
            a.projected = true;
            a.slotread = a.classread = false;
            out.Add(a);
        } else {
            // A loaded owner reference may only have a lifetime bound. Enumerate
            // the owners it can reach; never invent an exact owner from that bound.
            auto candidates = RootCandidates(t, Depth(a.root), !a.root || a.root->isglobal,
                                             true, false);
            Roots projected;
            projected.unknown = candidates.unknown;
            for (auto b : candidates.alts) {
                // A body checked during global initialization must still allow
                // for owners declared later, beside the already known ones.
                if (!b.root) {
                    if (!b.exact) projected.Add(b);
                    continue;
                }
                if (b.root == a.root) continue;
                if (IsClassRoot(b.root) || (b.root->type &&
                    TypeEq(ast.PlainOf(b.root->type), ast.PlainOf(t)))) {
                    b.root = RootComponent(b.root, t, field);
                    b.projected = true;
                    b.slotread = b.classread = false;
                    projected.Add(b);
                }
            }
            if (projected.None()) projected.Add({ a.root, false, a.from, a.slotread, a.classread });
            out.Add(projected);
        }
    }
    return out;
}

// The step of a path from a root struct of type t, where p points, into its
// field. What p says of the struct's storage holds of any of its fields
// (NoteByteViewIn): whether this one holds a byte view is on its own record.
inline void TypeCheck::StepIntoField(Prov &p, TypeExpr *t, int field) {
    p.TakeAlts(ProjectRoots(p, t, field));
    p.byteview = p.Any([&](const RootAlt &a) {
        if (!a.root) return p.byteview && !a.exact;
        if (!a.root->componentowner) return p.byteview;
        if (OuterLocal(a.root)) NoteEnvRead(a.root);
        return ByteViewIn(a.root);
    });
}

// Find the argument naming a class or an ancestor of a projected class.
inline int TypeCheck::ClassParam(FnSpec *spec, VarDef *root, bool &view) {
    for (auto r = root; r; r = r->componentowner)
        for (size_t p = 0; p < spec->params.size(); p++) {
            view = ViewClassOf(spec, p) == r;
            if (ParamClass(spec, p) == r || view) return (int)p;
        }
    return -1;
}

inline Roots TypeCheck::ProjectClass(VarDef *root, VarDef *base, const Roots &args) {
    if (root == base) return args;
    assert(root && root->componentowner);
    return ProjectRoots(ProjectClass(root->componentowner, base, args),
                        root->componentbase, root->componentfield);
}

inline Roots TypeCheck::MapClass(FnSpec *spec, VarDef *root, const vector<Val> &args) {
    bool view = false;
    auto p = ClassParam(spec, root, view);
    if (p < 0 || p >= (int)args.size()) return RootsOf(root);
    auto base = view ? ViewClassOf(spec, p) : ParamClass(spec, p);
    return ProjectClass(root, base, view ? args[p].held.AsRoots()
                                        : ClassArgRoots(spec->argtypes[p], args[p]));
}

inline VarDef *TypeCheck::NewVar(string_view name, TypeExpr *type, Line l, bool isvar,
                                VarDef *previous) {
    auto vd = ResetLocal(previous);
    vd->name = name;
    vd->type = type;
    vd->line = l;
    vd->isvar = isvar;
    vd->depth = CurDepth();
    vd->ownerspec = frames.back().spec;
    vars.push_back(vd);
    EachParBody([&](ParBody &pb, size_t) { pb.locals.insert(vd); });
    return vd;
}

// Name lookup: current frame's scopes innermost-out, then what the body sees
// outside them (free variables of nested fns / function values, §7.5), then
// globals, in the namespace order of spec §11.1, unless a type parameter or
// nested function of the name hides them. What a body
// finds outside its own scopes, at `use`, is part of its key (NoteEnvRead).
inline VarDef *TypeCheck::LookupVar(string_view name, string_view ns, Node *use) {
    auto top = (int)frames.size() - 1;
    for (auto i = (int)vars.size() - 1; i >= frames[top].varbase; i--)
        if (vars[i]->name == name) return vars[i];
    VarDef *found = nullptr;
    ForOuterVars(top, [&](VarDef *v) {
        if (v->name != name) return false;
        v->captured = true;
        found = v;
        return true;
    });
    if (found) {
        if (use) NoteEnvRead(found);
        return found;
    }
    if (use) DefaultScopeName(name, use, false);
    if (ScopeNameKind(name)) return nullptr;
    auto g = ast.LookupGlobal(name, ns);
    return g && !g->defs.empty() ? g->defs[0] : nullptr;
}

// What the scopes around a use make a name that no variable in scope has
// (§11.1): a type parameter, whatever it is bound to, or a nested function,
// either of which hides the globals and functions of the name. Null for
// neither: the name resolves in the namespace, then globally.
inline const char *TypeCheck::ScopeNameKind(string_view name) {
    const FnValBind *fn;
    if (auto t = LookupTypeParam(name, fn))
        return t->kind == TY_CONSTARG ? "integer generic parameter" : "type parameter";
    if (fn) return "type parameter";
    if (LookupLocalFn(name)) return "nested function";
    return nullptr;
}

// A parameter default names what a top-level declaration would (§7.1). The
// scope it is written in makes some names something else: a parameter of
// its function, a type parameter bound to a function value, and for a
// nested function a variable or nested function around the declaration, or
// such a type parameter of a function around it. Such a name in a default
// is an error, not the global or function of that name. `fnonly`: a function
// is looked up (a member call), which no variable of the name would be.
inline void TypeCheck::DefaultScopeName(string_view name, Node *at, bool fnonly) {
    if (name.find("::") != string_view::npos) return;
    auto fi = (int)frames.size() - 1;
    while (fi >= 0 && !frames[fi].decl && !frames[fi].defaultfn) fi = frames[fi].lexframe;
    if (fi < 0 || !frames[fi].defaultfn) return;
    auto &fr = frames[fi];
    auto sf = fr.defaultfn;
    auto error = [&](const string &what) {
        Error(at, cat("the default of parameter ", sf->params[fr.defaultparam].name, " of ",
                      sf->qname, " names ", what, ", which a default cannot: it names what a "
                      "top-level declaration can (§7.1)"));
    };
    if (!fnonly)
        for (auto &p : sf->params)
            if (p.name == name) error(cat("parameter ", name));
    // Whether a type parameter of f has the name, which hides what is around
    // f's declaration: the default sees it where it is bound to a type
    // (ParamDefaultEnv).
    auto typeparam = [&](SFunction *f) {
        for (auto &g : f->generics) {
            if (g.name != name) continue;
            for (auto &[n, t] : fr.lexspec->bindings)
                if (n == name) return true;
            error(cat("function value ", name));
        }
        return false;
    };
    if (typeparam(sf)) return;
    if (fr.defaultsite) {
        if (!fnonly)
            for (auto v : fr.defaultsite->vars)
                if (v->name == name) error(cat(name, ", a local where ", sf->name, " is declared"));
        for (auto &o : fr.defaultsite->fns)
            if (o.sf->name == name) error(cat(name, ", a nested function"));
    }
    for (auto o = sf->outer; o; o = o->outer)
        if (typeparam(o)) return;
}

// A nested function: visible from here to the end of the scope, checked when
// called and specialized per caller (§7.5). Its body names what is in scope
// here, whatever the call, as do the sizes in its signature, checked here, and
// may call every function declared in the blocks around it, so that nested
// functions call each other in either order. The functions of a name in the
// innermost block declaring one are its overload set, where of several with
// the same parameter types the latest declared at or before this point
// wins, then the first after it (LookupLocalFns).
inline void TypeCheck::DeclareLocalFn(FnDecl *fd) {
    for (auto &p : fd->sf->params)
        if (p.type) ConstNamesIn(p.type, &fd->sf->generics);
    for (auto t : fd->sf->rets) ConstNamesIn(t, &fd->sf->generics);
    auto top = (int)frames.size() - 1;
    auto &fr = frames[top];
    auto &site = declsites.emplace_back();
    // Its type parameters hide the variables of their names (§11.1).
    auto visible = [&](VarDef *v) {
        for (auto &g : fd->sf->generics)
            if (g.name == v->name) return false;
        return true;
    };
    for (auto i = (int)vars.size() - 1; i >= fr.varbase; i--)
        if (visible(vars[i])) site.vars.push_back(vars[i]);
    ForOuterVars(top, [&](VarDef *v) {
        if (visible(v)) site.vars.push_back(v);
        return false;
    });
    for (auto bp = blockpos.rbegin(); bp != blockpos.rend() && bp->scopeidx >= fr.scopebase; ++bp) {
        auto &stmts = bp->block->stmts;
        auto serial = scopes[bp->scopeidx].serial;
        auto at = std::min((int)bp->idx, (int)stmts.size() - 1);
        for (auto i = at; i >= 0; i--)
            if (auto d = Is<FnDecl>(stmts[i]))
                site.fns.push_back({ d->sf, fr.lexspec, serial, i });
        for (auto i = at + 1; i < (int)stmts.size(); i++)
            if (auto d = Is<FnDecl>(stmts[i]))
                site.fns.push_back({ d->sf, fr.lexspec, serial, i });
    }
    ForOuterFns(top, [&](const OuterFn &o) {
        site.fns.push_back(o);
        return false;
    });
    declsiteof[{ fr.lexspec, fd->sf }] = &site;
    localfns.push_back({ (int)scopes.size() - 1, fd->sf });
}

// The frame whose vars the above may address next: used to find a spec's
// frame index for lexparent chains. A function value's body environment
// (FnSpec::isfunval) is the frame checking the body.
inline int TypeCheck::FrameOfSpec(FnSpec *sp) {
    for (auto i = (int)frames.size() - 1; i >= 0; i--)
        if (frames[i].isfunval ? frames[i].lexspec == sp : frames[i].spec == sp) return i;
    return -1;
}

// The frame a body whose lexical parent is `env` looks names up in next. A
// function declared in a function value's body can be called after that
// body's check has ended (yielded as its value), and then continues in the
// nearest environment around the body still being checked, as one a
// finished block declared does.
inline int TypeCheck::LexFrame(FnSpec *env) {
    auto fi = FrameOfSpec(env);
    while (fi < 0 && env && env->isfunval) fi = FrameOfSpec(env = env->lexparent);
    return fi;
}

// The same for a specialization of sf in env. A global initializer's frame
// has no environment, so a function declared right in it has none either,
// as a top-level function has none, and continues in that frame, 0.
inline int TypeCheck::LexFrame(FnSpec *env, SFunction *sf) {
    return env ? LexFrame(env) : sf->isnested ? 0 : -1;
}

// The same for a function value's body: a block written in a global
// initializer continues in its frame too.
inline int TypeCheck::LexFrame(const FnValBind &fb) {
    return fb.named ? LexFrame(fb.env, fb.named) : fb.env ? LexFrame(fb.env) : 0;
}

// The frame scope index s belongs to: the innermost one whose scopes start
// at or below it.
inline int TypeCheck::FrameOfScope(int s) {
    for (auto fi = (int)frames.size() - 1; fi > 0; fi--)
        if (frames[fi].scopebase <= s) return fi;
    return 0;
}

// Whether code checked in frame fi can name the variables of frame target:
// fi is that frame, or nested in it lexically, as the bodies of the nested
// functions declared and the function values written there are (§7.5, §7.6).
inline bool TypeCheck::NamesFrame(int fi, int target) {
    for (; fi >= 0; fi = frames[fi].lexframe)
        if (fi == target) return true;
    return false;
}

// The specialization of the named function a lexical environment is in
// (null at globals): a function value's body is in the one it was written in.
inline FnSpec *TypeCheck::NamedSpec(FnSpec *env) {
    while (env && env->isfunval) env = env->lexparent;
    return env;
}

inline bool TypeCheck::LookupLocalFn(string_view name) {
    FnSpec *env;
    return !LookupLocalFns(name, env).empty();
}

inline small_vector<int, 8> TypeCheck::NamedFrames(int fi, FnSpec *spec) {
    small_vector<int, 8> chain;
    auto add = [&](int k) {
        for (; k >= 0; k = frames[k].lexframe) {
            if (find(chain.begin(), chain.end(), k) != chain.end()) break;
            chain.push_back(k);
            if (k == 0) break;
        }
    };
    auto envs = [&](FnSpec *sp) {
        if (!sp) return;
        for (auto &fv : sp->fnvals) add(LexFrame(fv.second.env));
    };
    add(fi);
    envs(spec);
    for (size_t k = 0; k < chain.size(); k++) envs(frames[chain[k]].spec);
    if (find(chain.begin(), chain.end(), 0) == chain.end()) chain.push_back(0);
    sort(chain.begin(), chain.end());
    return chain;
}

inline TypeCheck::FlowState TypeCheck::SaveFlow() {
    FlowState f;
    EachNamedVar((int)frames.size() - 1, CurRealFrame().spec, [&](int i) {
        auto v = vars[i];
        f.locals.push_back({ i, v, { v->assigned, v->maybeassigned, v->narrowed } });
        if (v->linear || v->linearborrow) f.lin.push_back({ i, v, v->lin });
    });
    // Globals' narrowing participates too (assignment in branches).
    for (auto v : narrowedglobals)
        if (v->narrowed) f.globals.push_back({ v, v->narrowed });
    f.reachable = reachable;
    f.kills = cur.kills;
    f.fills = cur.fills;
    return f;
}

inline void TypeCheck::RestoreFlow(const FlowState &f) {
    for (auto &e : f.locals) {
        if (!InScope(e.var, e.index)) continue;
        e.var->assigned = e.state.assigned;
        e.var->maybeassigned = e.state.maybeassigned;
        e.var->narrowed = e.state.narrowed;
    }
    for (auto &l : f.lin)
        if (InScope(l.var, l.index)) l.var->lin = l.flow;
    for (auto v : narrowedglobals) v->narrowed = nullptr;
    for (auto [v, narrowed] : f.globals) v->narrowed = narrowed;
    reachable = f.reachable;
    cur.kills = f.kills;
    cur.fills = f.fills;
}

inline TypeCheck::FlowMark TypeCheck::MarkFlow() {
    return { SaveFlow(), cur.linearfresh.size() };
}

inline void TypeCheck::RewindFlow(const FlowMark &m) {
    RestoreFlow(m.flow);
    if (cur.linearfresh.size() > m.fresh) cur.linearfresh.resize(m.fresh);
}

inline TypeCheck::FlowState TypeCheck::JoinFlow(const FlowState &a, const FlowState &b) {
    auto narrow = [&](TypeExpr *an, TypeExpr *bn) {
        return !a.reachable ? bn : !b.reachable ? an : an && bn ? an : nullptr;
    };
    // Project both snapshots onto the variables this region can still name.
    // A branch-local entry can outlive its scope in a break/arm snapshot;
    // even if its index is reused, its facts do not belong to the new local.
    auto at = [](const FlowState &f, size_t &p, const FlowEntry &e) -> VarFlow {
        while (p < f.locals.size() && f.locals[p].index < e.index) p++;
        if (p < f.locals.size() && f.locals[p].index == e.index && f.locals[p].var == e.var)
            return f.locals[p].state;
        return {};
    };
    auto linat = [](const FlowState &f, size_t &p, const LinearEntry &l) -> LinearFlow {
        while (p < f.lin.size() && f.lin[p].index < l.index) p++;
        if (p < f.lin.size() && f.lin[p].index == l.index && f.lin[p].var == l.var)
            return f.lin[p].flow;
        return {};
    };
    auto joined = SaveFlow();
    size_t p = 0, q = 0;
    for (auto &e : joined.locals) {
        auto aa = at(a, p, e), bb = at(b, q, e);
        e.state = { (!a.reachable || aa.assigned) && (!b.reachable || bb.assigned),
                    (a.reachable && aa.maybeassigned) || (b.reachable && bb.maybeassigned),
                    narrow(aa.narrowed, bb.narrowed) };
    }
    p = q = 0;
    for (auto &l : joined.lin) {
        auto aa = linat(a, p, l), bb = linat(b, q, l);
        l.flow = !a.reachable ? bb : !b.reachable ? aa : JoinLinear(aa, bb);
    }
    // A global stays narrowed where every reachable side narrowed it.
    if (!a.reachable) joined.globals = b.globals;
    else if (!b.reachable) joined.globals = a.globals;
    else {
        joined.globals.clear();
        for (auto &g : a.globals)
            for (auto &h : b.globals)
                if (h.first == g.first) joined.globals.push_back(g);
    }
    // A part stays emptied where every reachable side emptied it, since the
    // earlier of the two kills.
    if (!a.reachable) joined.kills = b.kills;
    else if (!b.reachable) joined.kills = a.kills;
    else {
        joined.kills.clear();
        for (auto &k : a.kills)
            for (auto &l : b.kills)
                if (k.container == l.container && k.base == l.base && k.path == l.path)
                    joined.kills.push_back({ k.container, k.base, k.path, std::min(k.at, l.at) });
    }
    joined.fills = JoinFills(a, b);
    joined.reachable = a.reachable || b.reachable;
    return joined;
}

inline bool TypeCheck::SameFlow(const FlowState &a, const FlowState &b) {
    return a == b;
}

inline void TypeCheck::MergeFlow(const FlowState &a, const FlowState &b) {
    RestoreFlow(JoinFlow(a, b));
}

// Optional narrowing (§3.8): a bare optional variable as a condition, and
// the obvious compositions. `sense` = the region where cond is true.
// `linearonly` leaves the types alone and settles just what a linear optional
// found null owes, where a `while` exits on its condition.
inline void TypeCheck::NarrowCond(Node *cond, bool sense, bool linearonly) {
    if (auto id = Is<Ident>(cond)) {
        if (!id->vdef) return;
        auto t = id->vdef->type;
        if (t && t->kind == TY_REF && t->ref->optional && sense && !id->vdef->narrowed &&
            !linearonly)
            SetNarrowed(id->vdef, NarrowedRef(t, cond->line));
        if (sense && !linearonly) NarrowIndex(id->vdef, cond->line);
        // A linear optional found null holds nothing: there is no obligation
        // left on this path.
        if (t && IsOptional(t) && !sense && id->vdef->linear && id->vdef->lin.state == LS_HELD) {
            id->vdef->lin.state = LS_EMPTY;
            id->vdef->lin.at = cond;
        }
        return;
    }
    if (auto u = Is<Unary>(cond)) {
        if (u->op == T_NOT) NarrowCond(u->child, !sense, linearonly);
        return;
    }
    if (auto b = Is<Binary>(cond)) {
        if ((b->op == T_ANDAND && sense) || (b->op == T_OROR && !sense)) {
            NarrowCond(b->left, sense, linearonly);
            if (!linearonly)
                for (auto v : b->rightkills) v->narrowed = nullptr;
            NarrowCond(b->right, sense, linearonly);
            return;
        }
        // o != null narrows where true; o == null narrows where false.
        if (b->op == T_EQ || b->op == T_NEQ) {
            auto other = Is<NullLit>(b->left) ? b->right
                                              : Is<NullLit>(b->right) ? b->left : nullptr;
            if (other) NarrowCond(other, b->op == T_NEQ ? sense : !sense, linearonly);
        }
        return;
    }
}

// A holder value bound to a new variable: the variable's contents are the
// value's, and the binding is a store like any other for the shrink rules,
// made where the initializer is.
inline void TypeCheck::NoteHolderBinding(VarDef *d, const Val &v, Node *at) {
    Saved<Node *> fit(fitnode, at);
    RecordStore(d, ContentsOf(v), v.byteview, nullptr, v.holderfrom);
}

// ------------------------------------------------------------------
// Small type constructors and views.

// What an optional reference type narrows to (§3.8): a plain reference to
// the same pointee under the same qualifier.
inline TypeExpr *TypeCheck::NarrowedRef(TypeExpr *t, Line l) {
    auto r = ast.RefTo(t->ref->sub, l);
    r->cq = t->cq;
    r->lq = t->lq;
    return r;
}

// Merges the values of two branches (for roots: the deeper — i.e. more
// conservative — root wins; writability must hold in both). A call merges
// the roots its callee's returns give the same way (CallResult).
inline Val TypeCheck::MergeVals(const Val &a, bool areach, const Val &b, bool breach, Node *at,
                                bool wantvalue) {
    if (!areach) return b;
    if (!breach) return a;
    if (wantvalue && a.type && b.type && a.type->lq != b.type->lq)
        Error(at, cat("branches disagree: one gives a linear value (", TypeStr(a.type->lq ? a.type : b.type),
                      "), which moves, and the other a ", TypeStr(a.type->lq ? b.type : a.type),
                      ", which it only borrows"));
    Val v;
    // Branches that are all integer constants are one of them, a constant
    // of no committed type yet (Val::litint, or Val::flexint where one is a
    // `~c` or a shift of a constant); floats of literals and the integers
    // beside them a float of literals (Val::litfloat). Either kind
    // of branch beside one of a type of its own adapts to that type, as it
    // would at any typed destination (§3.1, §6.3, §6.4): an integer constant
    // to an integer type it fits, a float of literals to a float's width.
    // The branches' nodes take the type the construct settles on
    // (RetypeBranches).
    auto isint = [&](const Val &x) { return x.type && IsIntT(LoadType(x.type)); };
    auto intlit = [&](const Val &x) {
        return x.unsized || x.ck == CK_INT || x.litint;
    };
    auto fltlit = [&](const Val &x) { return LitFloat(x) || isint(x); };
    auto adapt = [&](const Val &c, const Val &o) {
        if (!o.type || !c.type || TypeEq(c.type, o.type)) return false;
        if (o.type->kind == TY_FLT) {
            if (!LitFloat(c) || LitFloat(o)) return false;
            if (IsF32(o.type)) RelyOnNamed(c, at);
            return true;
        }
        if (o.type->kind != TY_INT || !isint(c) || intlit(o)) return false;
        if (c.unsized) {
            // A literal parameter adapts to the other branch like a
            // constant (§7.7).
            RecordLitAdapt(c, ast.NoIndex(o.type), at->line);
            return true;
        }
        if (!ConstsFit(c, o.type->intstorage)) return false;
        RelyOnNamed(c, at);
        return true;
    };
    // A [] does not adapt to another branch's type as a constant does: only
    // a destination gives it an element type, and the branches were checked
    // at that type where there is one.
    if (a.type && b.type && IsUntypedEmptyArray(a.type) != IsUntypedEmptyArray(b.type) &&
        wantvalue)
        Error(at, "cannot infer the element type of []: a [] branch takes none from the other "
                  "branches (§6.4)");
    int64_t alo, ahi, blo, bhi;
    if (IsIndexOpt(a.type) || IsIndexOpt(b.type)) {
        v.type = UnifyBranch(a.type, b.type, at, wantvalue);
    } else if (FlexConsts(a, alo, ahi) && FlexConsts(b, blo, bhi)) {
        // The construct no longer says which named constants it holds.
        RelyOnNamed(a, at);
        RelyOnNamed(b, at);
        v.type = TypeEq(a.type, b.type) ? a.type : ast.inttypes[IS_I64];
        v.flexint = a.flexint || b.flexint;
        v.litint = !v.flexint;
        v.litlo = std::min(alo, blo);
        v.lithi = std::max(ahi, bhi);
        v.nonneg = v.litint && v.litlo >= 0;
    } else if (fltlit(a) && fltlit(b) && (LitFloat(a) || LitFloat(b))) {
        v.type = !LitFloat(a) ? b.type : !LitFloat(b) ? a.type
                                        : UnifyBranch(a.type, b.type, at, wantvalue);
        v.litfloat = true;
        if (a.constfrom && b.constfrom) RelyOnNamed(b, at);
        v.constfrom = a.constfrom ? a.constfrom : b.constfrom;
    } else if (adapt(a, b)) {
        // A constant adapts to the number an index type holds (§3.11).
        v.type = ast.NoIndex(b.type);
    } else if (adapt(b, a)) {
        v.type = ast.NoIndex(a.type);
    } else {
        v.type = UnifyBranch(a.type, b.type, at, wantvalue);
    }
    // A holder value from either branch: what either's contents may point at.
    if (a.holderset || b.holderset) {
        v.holderset = true;
        v.contents = ContentsOf(a);
        v.contents.Add(ContentsOf(b));
    }
    v.isnull = a.isnull && b.isnull;   // Both null: still a null, which names no root.
    v.someindex = a.someindex && b.someindex;
    // Both []: still a [], which takes the array type it meets (§6.4).
    v.emptyarr = a.emptyarr && b.emptyarr;
    // Array literals of adaptable elements, of one type, adapt as one.
    if (a.litelems && b.litelems && TypeEq(a.type, b.type) && TypeEq(v.type, a.type)) {
        v.litelems = true;
        v.litlo = std::min(a.litlo, b.litlo);
        v.lithi = std::max(a.lithi, b.lithi);
    }
    v.storagebranches = a.storagebranches && b.storagebranches;
    v.isvarint = a.isvarint && b.isvarint;
    v.implicitcopy = a.implicitcopy ? a.implicitcopy : b.implicitcopy;
    v.refcopies = a.refcopies;
    v.refcopies.insert(v.refcopies.end(), b.refcopies.begin(), b.refcopies.end());
    // Wherever either branch's value may point, the merged one may (§9.2).
    v.TakeAlts(a);
    v.Add(b);
    v.writable = a.writable && b.writable;
    v.reusable = a.reusable & b.reusable;
    v.byteview = a.byteview || b.byteview;
    v.freshview = a.freshview || b.freshview;
    return v;
}

// Merges two branches' values as MergeVals does, but for a construct whose
// branches are checked a first time with no destination type (`onjoin`,
// CheckJoin): there arrays and slices of one element type join as a slice
// of it (§6.4) -- a slice and an array, or anything and a value joined so
// already -- and so do arrays of two different types, which stay an error
// unless a slice joins them too (joinhasslice). The joined value is only
// its type: the construct checks its branches again as values of it, each
// array a whole-array slice of itself, and they point where that says.
inline Val TypeCheck::JoinBranches(const Val &a, bool areach, const Val &b, bool breach,
                                   Node *at, bool wantvalue, bool onjoin) {
    if (!areach && !breach) {
        auto v = b;
        v.nominal = a.nominal && b.nominal && TypeEq(a.nominal, b.nominal) ? b.nominal : nullptr;
        return v;
    }
    if (!areach) return b;
    if (!breach) return a;
    auto elem = [](const Val &x) -> TypeExpr * {
        if (!x.type) return nullptr;
        if (x.type->kind == TY_SLICE) return x.type->sub;
        if (x.type->kind == TY_ARRAY) return x.type->arr->sub;
        return nullptr;
    };
    auto isslice = [](const Val &x) { return x.type->kind == TY_SLICE && !x.joinslice; };
    auto ea = elem(a), eb = elem(b);
    auto joins = onjoin && wantvalue && ea && eb && TypeEq(ea, eb);
    // Two slices, and two arrays of one type, are as they are.
    if (joins && !a.joinslice && !b.joinslice && isslice(a) == isslice(b) &&
        (isslice(a) || TypeEq(a.type, b.type)))
        joins = false;
    if (!joins) {
        // Arrays joined alone, meeting what joins nothing: they were the
        // first branches not to agree.
        NoArrayJoin(a);
        NoArrayJoin(b);
        return MergeVals(a, areach, b, breach, at, wantvalue);
    }
    Val v;
    v.type = ast.SliceOf(ea, at->line);
    // Read-only where a branch is: a const slice, or an array a view of
    // which would be (§9.5).
    auto readonly = [](const Val &x) {
        return x.type->kind == TY_SLICE ? x.type->cq : !x.writable;
    };
    v.type->cq = readonly(a) || readonly(b);
    v.joinslice = true;
    v.joinhasslice = a.joinhasslice || b.joinhasslice || isslice(a) || isslice(b);
    if (a.joinslice || b.joinslice) {
        auto &j = a.joinslice && !a.joinhasslice ? a : b;
        v.joinat = j.joinat;
        v.joina = j.joina;
        v.joinb = j.joinb;
    } else {
        v.joinat = at;
        v.joina = a.type;
        v.joinb = b.type;
    }
    return v;
}

// Whether a reference rooted at r may be stored inside a recursive cycle
// (§7.8): it points into static data, a global, a pool handed to the cycle,
// or a local of an enclosing function outside it, which all outlive every
// activation.
inline bool TypeCheck::CycleStorable(VarDef *r) {
    auto spec = CurRealFrame().spec;
    return !r || r->isglobal || r->poolclass ||
           (r->ownerspec && r->ownerspec != spec && !r->ownerspec->incycle &&
            !r->ownerspec->sf->isrec);
}

// The same of a value that may point at any of several places: each must be.
inline bool TypeCheck::CycleStorable(const Roots &r) {
    return r.All([&](const RootAlt &a) { return CycleStorable(a.root); });
}

// A branch's value outlives the scopes the branch opened: whatever receives
// the construct's value -- a call's argument, which is no store, included --
// gets it after they end. So a reference or slice it is, or one it holds,
// must not point into a variable declared in them or a temporary made there
// (§9.2). `depth` is the scope the construct is in, whose own statement's
// temporaries outlive the value.
inline void TypeCheck::CheckBranchRoot(const Val &v, int depth, Node *at, const char *construct) {
    auto t = v.type;
    if (!t || v.isnull) return;
    auto isrs = IsRefOrSlice(t);
    if (!isrs && !HoldsPlainRef(t)) return;
    const Roots &roots = isrs ? v.AsRoots() : ContentsOf(v);
    for (auto &a : roots.alts) {
        auto root = a.root;
        // The sentinel stands for a root not known yet, as for a binding.
        if (!root || root == temproot || Depth(root) <= depth + (IsTemp(root) ? 1 : 0))
            continue;
        auto what = !isrs ? "holds references" : t->kind == TY_SLICE ? "is a slice"
                                                                       : "is a reference";
        // The construct's own value is a temporary of its statement, so an
        // array every branch makes lives on where a view of it is taken
        // after the join.
        if (IsTemp(root))
            Error(at, cat("the ", construct, "'s value ", what, " rooted at a temporary, which "
                          "does not outlive it (§9.2): a temporary lasts until the end of its "
                          "statement, or of the block whose final expression made it; make the "
                          "value in a variable before the statement",
                          t->kind == TY_SLICE
                              ? ", or, where every branch makes a new array of one type, slice "
                                "the whole construct: `(if c { a } else { b })[..]`"
                              : "",
                          t->kind == TY_SLICE && IsU8(t->sub)
                              ? "; for byte-string branches (including mixed literals and "
                                "builders), declare an explicitly owned result: "
                                "`let text: u8[>..] = if c { a } else { b };`"
                              : ""));
        Error(at, cat("the ", construct, "'s value ", what, " rooted at ", root->name,
                      ", which does not outlive it (§9.2)"));
    }
}

// A by-value result codegen builds in temporary storage of its own (§9.2):
// the value of an if, match, block, loop or bare { }, which is a copy of
// what the branch taken produced even where that branch names a variable,
// that of a function value's call, and an array default<T>() fills. Like
// a call's result, a view of it is rooted at the temporary, not at the
// storage it was copied from (a variable, or a temporary of a scope the
// construct has left), it names no storage to bind by reference, and it is
// read-only: a write would change the copy and nothing else. What it holds
// still points where the source's contents do. A reference is the reference
// itself, and so is a slice, pointing where the source does, as writable;
// but the slot holding the slice is the temporary, no storage to bind
// either (Val::slot). A reference parameter binds the storage a construct's
// branches name instead (CheckBranchCopy), never the construct itself.
inline Val TypeCheck::TempCopy(Val v) {
    if (v.type && ClassOf(v.type) == SC_ROOT)
        Error(v.type->line, "root owners cannot be copied into a temporary");
    if (!v.type || v.isnull || v.type->kind == TY_REF || v.type->kind == TY_VOID ||
        v.type->kind == TY_FN)
        return v;
    v.lvalue = false;
    v.pointee = false;
    if (v.type->kind == TY_SLICE) {
        v.slot = Prov {};
        v.hasslot = false;
        return v;
    }
    if (!v.holderset && HoldsPlainRef(v.type)) {
        // What the source holds is bounded by its storage, as a container
        // read's is (ContainerRead).
        v.contents = HeldAt(v);
        v.holderfrom = HolderSource(v);
        v.holderset = true;
    }
    v.Set(TempRoot(), false);
    v.reached = nullptr;
    v.writable = false;
    return v;
}

// A construct whose value settled on the type t (§6.3, §6.4): each
// branch's value takes it, and each break's that gives the construct one,
// down through the constructs nested as branches. So does the value of a
// block that the call x runs (§7.6).
inline void TypeCheck::RetypeBranches(Node *x, TypeExpr *t) {
    auto block = [&](Block *b) {
        if (!b || !b->tail || !b->exprtype || b->exprtype->kind == TY_VOID) return;
        b->exprtype = t;
        RetypeBranch(b->tail, t);
    };
    auto breaks = [&](vector<Break *> &bs) { for (auto br : bs) RetypeBranch(br->val, t); };
    if (auto b = Is<Block>(x)) {
        block(b);
    } else if (auto e = Is<EarlyBlock>(x)) {
        block(e->body);
        breaks(e->breaks);
    } else if (auto l = Is<LoopExpr>(x)) {
        breaks(l->breaks);
    } else if (auto i = Is<IfExpr>(x)) {
        block(i->thenb);
        if (i->elseb) RetypeBranch(i->elseb, t);
    } else if (auto m = Is<MatchExpr>(x)) {
        for (auto &arm : m->arms) RetypeBranch(arm.body, t);
    } else if (auto c = Is<Call>(x)) {
        block(c->fvbody);
    }
}

// One branch's value, of a construct now of type t: an integer converts to a
// float t in a node of its own (ToFloat); an integer constant, which a type
// wider than its own receives as it is, takes any other t; and a float of
// literals takes an f32 t, and an integer computed from constants through a
// shift (Val::flexint) any integer t, in every node computing it
// (RetypeFlex, RetypeFlexInt).
inline void TypeCheck::RetypeBranch(Node *&n, TypeExpr *t) {
    if (!n || !n->exprtype || n->exprtype->kind == TY_VOID) return;   // It diverges.
    if (Is<Block>(n) || Is<EarlyBlock>(n) || Is<IfExpr>(n) || Is<MatchExpr>(n) ||
        Is<LoopExpr>(n) || (Is<Call>(n) && Is<Call>(n)->fvbody)) {
        n->exprtype = t;
        RetypeBranches(n, t);
        return;
    }
    auto nt = LoadType(n->exprtype);
    if (TypeEq(nt, t)) return;
    auto b = Is<Binary>(n);
    auto u = Is<Unary>(n);
    if (Is<NullLit>(n)) n->exprtype = t;
    else if (IsIntT(nt) && t->kind == TY_FLT) ToFloat(n, nt, t);
    else if (IsIntT(t) && ((b && b->flexint) || (u && u->flexint))) RetypeFlexInt(n, t);
    else if (IsIntT(nt) && IsIntT(t) && !ImplicitInt(nt->intstorage, t->intstorage))
        n->exprtype = t;
    else if (nt->kind == TY_FLT && IsF32(t)) RetypeFlex(n, t);
}

// A control construct's value (§6.4), which `check` checks at a
// destination type. With none, a first check takes its branches as they
// are, the construct on joinpath; where they join as a slice there
// (JoinBranches) -- a string literal in one, an array in another -- a
// second checks them as values of that slice type, each array a
// whole-array slice of itself rather than the copy the construct's value
// otherwise is (TempCopy). The first check's warnings, and the copies of
// non-fixed storage it would report (CheckBranchCopy), wait until it is
// known to stand, and the second replaces what it logged for the
// construction checks (growlog). A construct already on the path is a
// branch of the one whose first check it is part of, which settles its
// value.
template<typename F> Val TypeCheck::CheckJoin(Node *x, TypeExpr *expected, F check) {
    if ((expected && expected->kind != TY_VOID) || joinpath == x) return check(expected);
    auto entry = SaveFlow();
    auto warnbase = cur.pendingwarnings.size();
    auto growbase = cur.growlog.size();
    Val v;
    {
        struct Probe {
            TypeCheck &tc;
            JoinPathScope js;
            Probe(TypeCheck &t, Node *n) : tc(t), js(t, n) { tc.cur.joinprobes++; }
            ~Probe() { tc.cur.joinprobes--; }
        } probe(*this, x);
        v = check(expected);
    }
    // Arrays of different types alone: an argument's are its call's to
    // judge against the parameter (argpath).
    if (v.joinslice && !v.joinhasslice) {
        if (argpath != x) NoArrayJoin(v);
        if (!WarningsHeld()) FlushWarnings();
        return v;
    }
    if (v.joinslice) {
        RestoreFlow(entry);
        cur.pendingwarnings.resize(warnbase);
        // The second check logs the growths and shrinks in the branches
        // again, for the values under construction around the construct.
        cur.growlog.resize(growbase);
        // The construct is no typed slot and constructs into no storage of
        // its own: what receives its value judges it as a slice's.
        DestScope ds(*this, Dest {});
        SlotScope ss(*this, false);
        return check(v.type);
    }
    if (!WarningsHeld()) FlushWarnings();
    // An argument's is left to its check against its parameter (argpath).
    if (v.implicitcopy && argpath != x) ImplicitCopyError(v.implicitcopy);
    // Numeric branches join as one type (MergeVals), which each branch's
    // value, checked with none, now takes.
    if (v.type && (IsIntT(v.type) || v.type->kind == TY_FLT)) RetypeBranches(x, v.type);
    return TempCopy(v);
}

inline Val TypeCheck::CheckIf(IfExpr *x, TypeExpr *expected, bool wantvalue) {
    auto onpath = argpath == x;
    auto onjoin = joinpath == x;
    CheckCond(x->cond);
    auto entry = SaveFlow();
    NarrowCond(x->cond, true);
    Val tv;
    {
        PathScope ps(*this, onpath ? x->thenb : nullptr);
        JoinPathScope js(*this, onjoin ? x->thenb : nullptr);
        tv = CheckBlockVal(x->thenb, expected, wantvalue);
    }
    auto aflow = SaveFlow();
    RestoreFlow(entry);
    Val ev = VoidVal();
    NarrowCond(x->cond, false);
    PathScope ps(*this, onpath ? x->elseb : nullptr);
    JoinPathScope js(*this, onjoin ? x->elseb : nullptr);
    if (auto ei = Is<IfExpr>(x->elseb)) {
        // On the node path, whose later parts are what its own condition
        // decides between (AfterHead).
        NodeScope ns(*this, ei);
        ev = CheckIf(ei, expected, wantvalue);
    } else if (x->elseb) {
        ev = CheckBlockVal((Block *)x->elseb, expected, wantvalue);
    } else if (wantvalue) {
        Error(x, "an if used as a value requires an else branch");
    }
    // A nested else-if is checked here rather than through its own Check,
    // so its type is settled here too, void where it never produces.
    if (x->elseb) x->elseb->exprtype = ev.type ? ev.type : ast.voidtype;
    auto bflow = SaveFlow();
    Node *last = nullptr;
    if (!blockpos.empty()) {
        auto b = blockpos.back().block;
        last = b->tail ? b->tail : b->stmts.empty() ? nullptr : b->stmts.back();
    }
    x->flat = last == x && x->elseb && entry.reachable && !bflow.reachable;
    RestoreFlow(entry);
    MergeFlow(aflow, bflow);
    LinearAgree(x, "if");
    if (!wantvalue) return VoidVal();
    auto v = JoinBranches(tv, aflow.reachable, ev, bflow.reachable, x, wantvalue, onjoin);
    // On joinpath the construct that started it makes the copy (CheckJoin).
    return onjoin ? v : TempCopy(v);
}

inline Val TypeCheck::CheckBranchBody(Node *&body, TypeExpr *expected, bool wantvalue, bool onpath,
                                      bool onjoin) {
    if (!wantvalue) {
        CheckStmtExpr(body);
        return VoidVal();
    }
    PathScope ps(*this, onpath ? body : nullptr);
    JoinPathScope js(*this, onjoin ? body : nullptr);
    return CheckValue(body, expected, false, CopiesBranch(expected));
}

inline Val TypeCheck::CheckBlockBody(Block *b, TypeExpr *expected, bool wantvalue, bool onpath,
                                     bool onjoin) {
    BlockScope bs(*this, b);
    CheckStmts(b);
    auto v = VoidVal();
    if (b->tail) {
        v = CheckBranchBody(b->tail, expected, wantvalue, onpath, onjoin);
    }
    if (reachable)
        DeferShrinksLeaving(b->tail ? b->tail : b->stmts.empty() ? b : b->stmts.back(),
                            blockpos.back().scopeidx);
    if (b->tail && wantvalue)
        DeferShrinksAtExit(b->tail, v, expected ? expected : v.type,
                           blockpos.back().scopeidx, "end a block with");
    return v;
}

inline Val TypeCheck::CheckBlockVal(Block *b, TypeExpr *expected, bool wantvalue) {
    auto onpath = argpath == b;
    auto onjoin = joinpath == b;
    PushScope(b->expansionboundary ? SK_EXPANSION : SK_PLAIN);
    auto v = CheckBlockBody(b, expected, wantvalue, onpath, onjoin);
    if (!b->tail && wantvalue && reachable && expected && expected->kind != TY_VOID)
        Error(b, "block used as a value must end in an expression");
    if (!reachable) Bottom(v);  // The block never produces.
    PopScope();
    CheckBranchRoot(v, CurDepth(), b->tail, "block");
    b->exprtype = v.type ? v.type : ast.voidtype;
    return v;
}

inline Val TypeCheck::CheckMatch(MatchExpr *m, TypeExpr *expected, bool wantvalue) {
    // Arms a `const for` generates join the list first, so that every check
    // below is the one a written match gets (spec §6.5).
    ExpandArms(m->arms);
    if (m->arms.empty()) Error(m, "match has no arms: its const for generated none");
    auto onpath = argpath == m;
    auto onjoin = joinpath == m;
    Val sv;
    {
        FlagScope rs(inreturn, false);
        DestScope ds(*this, Dest {});
        sv = CheckV(m->scrutinee, nullptr);
    }
    // A reference to an integer reads as its pointee (§3.8); one to an ADT
    // is kept, its tag and payload read where the value lies.
    if (IsPlainRef(sv.type) && IsIntT(LoadType(sv.type->ref->sub))) sv = DecayRef(sv);
    m->scrutinee->exprtype = sv.type;
    auto st = sv.type;
    if (IsIndexOpt(st)) OptIndexError(m->scrutinee, st);
    TypeExpr *enumtype = nullptr;
    if (st->kind == TY_REF) {
        if (st->ref->optional)
            Error(m, "optional value must be narrowed (if/guard/assert), not matched");
        if (st->ref->sub->kind == TY_ENUM) enumtype = st->ref->sub;
    } else if (st->kind == TY_ENUM) {
        enumtype = st;
    }
    // A bound variant retains its concrete ADT identity across modes and
    // cannot become a same-named constant in an integer match.
    for (auto &arm : m->arms) {
        for (auto &pi : arm.pat.items) {
            auto owner = pi.variantowner;
            if (owner && (!enumtype || !SameAdt(owner, enumtype)))
                Error(arm.body, cat("const for variant ", ExprStr(pi.lo), " belongs to ",
                                    TypeStr(owner), ", not ", TypeStr(enumtype ? enumtype : st)));
        }
    }
    auto entry = SaveFlow();
    Val result;
    auto resultreach = false;
    auto first = true;
    FlowState acc;
    auto DoArm = [&](MatchArm &arm, VarDef *binder) {
        RestoreFlow(entry);
        PushScope(SK_PLAIN);
        if (binder) vars.push_back(binder);
        auto av = CheckBranchBody(arm.body, expected, wantvalue, onpath, onjoin);
        auto aflow = SaveFlow();
        if (!reachable) Bottom(av);
        PopScope();
        CheckBranchRoot(av, CurDepth(), arm.body, "match arm");
        if (first) {
            result = av;
            resultreach = aflow.reachable;
            acc = aflow;
            first = false;
        } else {
            result = JoinBranches(result, resultreach, av, aflow.reachable, m, wantvalue, onjoin);
            resultreach = resultreach || aflow.reachable;
            // Accumulate the join of all arms' flow.
            acc = JoinFlow(acc, aflow);
        }
    };
    for (size_t i = 0; i + 1 < m->arms.size(); i++)
        if (m->arms[i].pat.kind == P_WILDCARD)
            Error(m->arms[i + 1].body, "_ must be the last match arm");
    if (enumtype) {
        auto inst = GetEnumInst(enumtype);
        auto en = inst->en;
        vector<bool> covered(en->variants.size(), false);
        auto haswild = false;
        for (auto &arm : m->arms) {
            if (arm.pat.kind == P_WILDCARD) {
                haswild = true;
                DoArm(arm, nullptr);
                continue;
            }
            arm.variants.clear();
            for (auto &pi : arm.pat.items) {
                auto id = Is<Ident>(pi.lo);
                if (!id || pi.hi || id->name.find("::") != string_view::npos)
                    Error(arm.body, "ADT match arms are variant names (or _)");
                auto found = en->FindVariant(id->name);
                if (!found && en->broken) throw Abandoned {};
                if (!found)
                    Error(arm.body, cat("enum ", en->name, " has no variant named ", id->name));
                auto vi = en->VariantIndex(found);
                if (covered[vi]) {
                    auto &vs = arm.variants;
                    Error(arm.body, find(vs.begin(), vs.end(), found) != vs.end()
                                        ? cat("variant ", id->name, " is listed twice")
                                        : cat("variant ", id->name, " is already matched by "
                                              "an earlier arm"));
                }
                covered[vi] = true;
                arm.variants.push_back(found);
            }
            // Only a lone variant has a binder (the parser's rule).
            auto found = arm.variants[0];
            VarDef *binder = nullptr;
            if (!arm.pat.binder.empty()) {
                // An arm a const for generated binds a payload-less variant
                // too, to an empty value of its variant type: generic code
                // writes one arm for every variant (spec §6.5).
                if (!found->has_payload && !arm.generated)
                    Error(arm.body, cat("variant ", found->name, " has no payload to bind"));
                auto vt = ast.VariantTypeOf(enumtype, found, m->line);
                // Packed resizable ADTs have one owning header, but no
                // persistent header for a payload view (C.2). Do not let
                // the backend manufacture a plain pointer or a stale copy.
                if (ClassOf(vt) == SC_RESIZABLE)
                    Error(arm.body, "binding a resizable ADT payload is not supported by "
                                    "the C backend yet; match its tag without a payload "
                                    "binder, or use a standalone resizable struct");
                binder = ResetLocal(arm.binder);
                binder->name = arm.pat.binder;
                binder->line = m->line;
                binder->depth = CurDepth() + 1;
                binder->ownerspec = frames.back().spec;
                binder->assigned = binder->maybeassigned = true;
                if (arm.pat.byref) {
                    // `Variant &b`: only variable-mode payloads may be
                    // bound by reference — a fixed-mode value may be
                    // overwritten with another variant, so references
                    // into its payload are illegal (§3.5, §8.1). A
                    // resizable value is assignable whole (§4.4), which
                    // replaces its variant the same way.
                    if (!enumtype->enu->varmode)
                        Error(arm.body, cat("cannot bind the payload of fixed-mode ",
                                            enumtype->enu->en->name, " by reference "
                                            "(§3.5); bind by value: ", found->name,
                                            " ", arm.pat.binder));
                    if (ClassOf(enumtype) == SC_RESIZABLE)
                        Error(arm.body, cat("cannot bind the payload of resizable ",
                                            enumtype->enu->en->name, " by reference: a "
                                            "whole assignment may replace its variant "
                                            "(§3.5); bind by value: ", found->name,
                                            " ", arm.pat.binder));
                    binder->type = ast.RefTo(vt, m->line);
                    BindProv(binder, sv);
                    ReadBack held;
                    if (TempContents(sv, held)) NoRelRefTempRead(m->scrutinee, enumtype, vt);
                } else {
                    if (HasRelRefT(vt))
                        FixError(arm.body, cat("payload of ", found->name, " contains "
                                               "self-relative references; bind it by reference "
                                               "(&", arm.pat.binder, ")"), arm.pat.binder, true);
                    binder->type = vt;  // Payload copy, any mode (§8.1).
                    binder->isvar = false;
                    binder->copybind = true;
                    binder->copywritable = sv.writable && enumtype->enu->varmode &&
                                           ClassOf(enumtype) != SC_RESIZABLE;
                    if (HoldsPlainRef(vt)) {
                        // A copied payload holding references: its contents
                        // are the scrutinee's, and its source the one
                        // container the scrutinee lies in, as a field's read
                        // out of it are (ContainerRead); the copy is a store
                        // the match makes.
                        ReadBack contents;
                        auto intemp = TempContents(sv, contents);
                        Roots held = intemp ? contents.roots : HeldAt(sv, true);
                        if (!intemp)
                            for (auto &a : held.alts) a.slotread = true;
                        Saved<Node *> fit(fitnode, m);
                        RecordStore(binder, held, LoadsByteView(sv, vt), nullptr,
                                    intemp ? contents.from : HolderSource(sv));
                    }
                }
                arm.binder = binder;
            }
            DoArm(arm, binder);
        }
        // A value a yield's `as` list narrowed is one of the listed variants.
        const vector<SVariant *> *oneof = nullptr;
        if (auto y = Is<Yield>(m->scrutinee); y && y->accepts.size() > 1) oneof = &y->accepts;
        if (auto id = Is<Ident>(m->scrutinee); id && id->vdef && !id->vdef->oneof.empty())
            oneof = &id->vdef->oneof;
        if (oneof)
            for (size_t i = 0; i < en->variants.size(); i++)
                covered[i] = covered[i] ||
                             find(oneof->begin(), oneof->end(), &en->variants[i]) == oneof->end();
        if (!haswild)
            for (size_t i = 0; i < en->variants.size(); i++)
                if (!covered[i])
                    Error(m, cat("match does not cover variant ", en->name, ".",
                                 en->variants[i].name));
    } else if (IsIntT(LoadType(st))) {
        auto sit = LoadType(st)->intstorage;
        auto haswild = false;
        // A pattern's value: a literal or a named constant, which is a let
        // or const global, as an array size names (§11.1). A local of the
        // name hides the global here as it does anywhere else.
        auto PatternValue = [&](Node *n, bool &uns) {
            auto u = Is<Unary>(n);
            if (auto id = Is<Ident>(u ? u->child : n)) {
                ConstName(id, "match pattern");
                auto g = id->genericint ? nullptr : ast.LookupGlobal(id->name, id->ns);
                if (!g && !id->genericint)
                    Error(n, cat("unknown constant ", id->name, " in an integer match"));
                if (g && g->isvar)
                    Error(n, cat("match pattern ", id->name, " names a var global, "
                                 "not a constant"));
            }
            Val v;
            bool literal;
            set<VarDecl *> visiting;
            ConstUse use { n, "match pattern" };
            if (!ConstIntValue(n, v, literal, visiting, &use))
                Error(n, "constant integer expression expected for match pattern");
            // `~c` is ~c at the scrutinee's width, where c fits it; where it
            // does not, i64's ~c does not either.
            if (v.notconst && FitsIntStorage(v.litlo, false, sit)) {
                v.ival = WrapStorage(v.ival, sit);
                v.uns = sit == IS_U64 && v.ival < 0;
            }
            uns = v.uns;
            return v.ival;
        };
        // Values order as unsigned keys: a u64's as they are, any other type's
        // (which fit an i64) with the sign bit flipped.
        auto key = [&](int64_t v) {
            return sit == IS_U64 ? (uint64_t)v : (uint64_t)v ^ (1ull << 63);
        };
        auto written = [&](const PatItem &pi) {
            return pi.hi ? cat(ExprStr(pi.lo), "..", ExprStr(pi.hi)) : ExprStr(pi.lo);
        };
        // Literals, negated ones included (the parser folds those), which
        // unlike named constants cannot be aliases of each other.
        auto literal = [](const PatItem &pi) {
            return Is<IntLit>(pi.lo) && (!pi.hi || Is<IntLit>(pi.hi));
        };
        auto shown = [&](const PatItem &pi, const ArmRange &r) {
            if (literal(pi)) return written(pi);
            auto num = [&](int64_t v) {
                return sit == IS_U64 ? to_string((uint64_t)v) : to_string(v);
            };
            return cat(written(pi), " (", num(r.lo),
                       pi.hi ? cat("..", num((int64_t)((uint64_t)r.hi + 1))) : "", ")");
        };
        // What earlier arms match: sorted, disjoint, non-adjacent key ranges,
        // so a pattern that several arms cover between them lies in one.
        vector<pair<uint64_t, uint64_t>> earlier;
        for (auto &arm : m->arms) {
            if (arm.pat.kind == P_WILDCARD) { haswild = true; DoArm(arm, nullptr); continue; }
            if (!arm.pat.binder.empty())
                Error(arm.pat.items[0].lo, cat("constant pattern ", ExprStr(arm.pat.items[0].lo),
                                               " has no payload to bind"));
            arm.ranges.clear();
            for (auto &pi : arm.pat.items) {
                auto ul = false, uh = false;
                ArmRange r;
                r.lo = PatternValue(pi.lo, ul);
                auto end = pi.hi ? PatternValue(pi.hi, uh) : r.lo;
                // Pattern values must fit the scrutinee's type (§8.1).
                if (!FitsIntStorage(r.lo, ul, sit) || (pi.hi && !FitsIntStorage(end, uh, sit)))
                    Error(arm.body, cat("match pattern does not fit the scrutinee "
                                        "type ", TypeStr(st)));
                // The arm keeps the last value it matches: the value past it,
                // which a range's end names, does not exist at the top of a type.
                r.hi = r.lo;
                if (pi.hi) {
                    if (sit == IS_U64 ? (uint64_t)end <= (uint64_t)r.lo : end <= r.lo)
                        Error(arm.body, "empty range in match pattern");
                    r.hi = (int64_t)((uint64_t)end - 1);
                }
                auto klo = key(r.lo), khi = key(r.hi);
                for (auto &[a, b] : earlier)
                    if (a <= klo && khi <= b)
                        Error(pi.lo, cat("match pattern ", shown(pi, r), " never matches: "
                                         "earlier arms match all of its values"));
                // Within an arm, differently named constants may overlap: they
                // can be one value's aliases.
                for (size_t j = 0; j < arm.ranges.size(); j++) {
                    auto &pj = arm.pat.items[j];
                    auto &rj = arm.ranges[j];
                    if (std::max(klo, key(rj.lo)) > std::min(khi, key(rj.hi))) continue;
                    if (written(pi) == written(pj))
                        Error(pi.lo, cat("match pattern ", written(pi), " is listed twice"));
                    if (literal(pi) && literal(pj))
                        Error(pi.lo, cat("match patterns ", written(pj), " and ", written(pi),
                                         " overlap"));
                }
                arm.ranges.push_back(r);
            }
            for (auto &r : arm.ranges) earlier.push_back({ key(r.lo), key(r.hi) });
            sort(earlier.begin(), earlier.end());
            vector<pair<uint64_t, uint64_t>> merged;
            for (auto &kr : earlier) {
                if (merged.empty() || (merged.back().second != UINT64_MAX &&
                                       kr.first > merged.back().second + 1))
                    merged.push_back(kr);
                else
                    merged.back().second = std::max(merged.back().second, kr.second);
            }
            earlier = std::move(merged);
            DoArm(arm, nullptr);
        }
        if (!haswild) Error(m, "integer match requires a _ arm");
    } else {
        Error(m, cat("cannot match on a value of type ", TypeStr(st)));
    }
    if (!first) RestoreFlow(acc);
    reachable = resultreach;
    LinearAgree(m, "match");
    if (!wantvalue) return VoidVal();
    return onjoin ? result : TempCopy(result);
}

inline Val TypeCheck::CheckEarlyBlock(EarlyBlock *x, TypeExpr *expected, bool wantvalue) {
    auto onpath = argpath == x;
    auto onjoin = joinpath == x;
    x->breaks.clear();
    PushScope(SK_BLOCK, x);
    if (wantvalue) {
        scopes.back().breakexpected = expected;
        scopes.back().breakdest = curdst;
        scopes.back().onargpath = onpath;
        scopes.back().onjoinpath = onjoin;
        scopes.back().inreturn = inreturn;
    }
    auto v = CheckBlockBody(x->body, expected, wantvalue, onpath, onjoin);
    if (!reachable) v.type = nullptr;
    auto sc = scopes.back();
    PopScope();
    x->body->exprtype = v.type ? v.type : ast.voidtype;
    JoinBreakFlow(sc, true);
    reachable = reachable || sc.hasbreak;  // Exits via the tail or any break.
    LinearAgree(x, "block");
    if (!wantvalue) return VoidVal();
    CheckBranchRoot(v, CurDepth(), x->body->tail, "block");
    if (sc.breaktype) CheckBranchRoot(sc.breakvalue, CurDepth(), x, "block");
    // The tail exits the block with a value as `break E` does (§6.4).
    if (sc.valuelessbreak && v.type && v.type->kind != TY_VOID)
        Error(x, "this construct mixes valueless and valued breaks");
    Val r = sc.breaktype ? JoinBranches(v, v.type != nullptr, sc.breakvalue, true, x, wantvalue,
                                        onjoin) : v;
    if (!r.type) r.type = ast.voidtype;
    return onjoin ? r : TempCopy(r);
}

// A loop body: its statements, then a tail that is a statement like any
// other (only a `break` gives a loop a value, §6.5).
inline void TypeCheck::CheckLoopBody(Block *body) {
    CheckBlockBody(body, nullptr, false, false, false);
}

// A loop, whatever its header, checked to a fixpoint of what its body
// feeds back to its head (LoopPass): `pass` checks one iteration in the
// loop's scope, from the state `head`, which starts as the entry state and
// becomes the join of the entry with the pass's back edges -- the end of
// the body, every continue -- the state every iteration but the first
// starts in. A pass that changed no fact fed back and read no variable
// before its binding was checked against the settled facts, so its errors
// stood and it was the last; one that read such a variable is followed by
// a settled pass, which reads it as outside a loop would. The loop's
// scope, with its breaks, is the caller's to read off; the flow is left at
// the head, where a for exits once its iterations run out, and the caller
// leaves the loop in the join of the states it exits in, its breaks'
// among them (JoinBreakFlow).
inline TypeCheck::Scope TypeCheck::CheckLoopPasses(Node *x, FlowState &head,
                                                   const function<void()> &pass) {
    auto entry = head;
    auto firstbase = storeevents.size();
    auto warnbase = cur.pendingwarnings.size();
    auto settled = false;
    Scope sc;
    // What a pass feeds back only grows, so the passes are bounded by the
    // variables in scope and their roots. A pass may move a fact on by just
    // one variable (`a = b; b = c; ...`), so the limit grows with them.
    auto maxpasses = 16 + (int)head.locals.size();
    for (auto passes = 0;; passes++) {
        if (passes >= maxpasses)
            Error(x, cat("this loop's checking does not settle (internal limit of ", maxpasses,
                         " passes)"));
        RestoreFlow(head);
        cur.pendingwarnings.resize(warnbase);
        cur.looppasses.push_back({ (int)scopes.size(), firstbase, storeevents.size(), settled });
        PushScope(SK_LOOP, x);
        pass();
        auto &s = scopes.back();
        if (reachable) {
            // The body's defers run before the next iteration.
            RunDeferKills((int)scopes.size() - 1);
            s.backedge = s.backedges ? JoinFlow(s.backedge, SaveFlow()) : SaveFlow();
            s.backedges = true;
        }
        sc = s;
        PopScope();
        auto lp = cur.looppasses.back();
        cur.looppasses.pop_back();
        auto next = sc.backedges ? JoinFlow(entry, sc.backedge) : entry;
        // What is written stays written, so the back edges have it all.
        next.fills = entry.fills;
        // A linear variable held on entry that an iteration consumed: the
        // next pass meets it at the consume, which says so (UseLinear).
        if (linearused) {
            size_t p = 0;
            for (auto &l : next.lin) {
                if (l.flow.state != LS_MIXED) continue;
                while (p < entry.lin.size() && entry.lin[p].index < l.index) p++;
                if (p < entry.lin.size() && entry.lin[p].var == l.var &&
                    entry.lin[p].flow.state != LS_MIXED)
                    l.flow.claim = -1;
            }
        }
        auto changed = lp.changed || !SameFlow(next, head);
        head = next;
        if (changed) continue;
        if (settled || !(lp.sawunbound || lp.deferred)) break;
        settled = true;
    }
    RestoreFlow(head);
    if (!WarningsHeld()) FlushWarnings();
    return sc;
}

inline Val TypeCheck::CheckLoop(LoopExpr *x, TypeExpr *expected, bool wantvalue) {
    auto head = SaveFlow();
    auto onpath = argpath == x;
    auto onjoin = joinpath == x;
    auto sc = CheckLoopPasses(x, head, [&] {
        x->breaks.clear();
        if (wantvalue) {
            scopes.back().breakexpected = expected;
            scopes.back().breakdest = curdst;
            scopes.back().onargpath = onpath;
            scopes.back().onjoinpath = onjoin;
            scopes.back().inreturn = inreturn;
        }
        CheckLoopBody(x->body);
    });
    JoinBreakFlow(sc, false);
    reachable = sc.hasbreak;  // A loop only exits via break.
    LinearAgree(x, "loop");
    if (!wantvalue || !sc.breaktype) return VoidVal();
    CheckBranchRoot(sc.breakvalue, CurDepth(), x, "loop");
    return onjoin ? sc.breakvalue : TempCopy(sc.breakvalue);
}

inline void TypeCheck::CheckWhile(While *x) {
    // The condition runs before every iteration: what it narrows holds in
    // the body each time, a rebind inside the body un-narrows from that
    // point on, and the loop exits in the state the condition's last run
    // leaves, it being false, or at a break.
    auto head = SaveFlow();
    FlowState exit;
    auto sc = CheckLoopPasses(x, head, [&] {
        CheckCond(x->cond);
        exit = SaveFlow();
        NarrowCond(x->cond, true);
        CheckLoopBody(x->body);
    });
    RestoreFlow(exit);
    if (linearused) NarrowCond(x->cond, false, true);
    JoinBreakFlow(sc, true);
    LinearAgree(x, "loop");
}

inline void TypeCheck::CheckFor(ForLoop *x) {
    FlagScope rs(inreturn, false);   // No part of a value being returned.
    auto byref = x->byref;
    TypeExpr *bindtype = nullptr;
    TypeExpr *elemtype = nullptr;   // The array's element type, where it has one.
    Prov iterprov;   // What a reference binding points into.
    ReadBack contents;   // Where the elements point, when the array is a temporary.
    auto intemp = false;
    // The sequence is a slice, or was reached through a loaded reference or
    // slice: its storage is behind a view, not a variable's own (ParOwned).
    auto seqview = false;
    // A binder's written integer type (§6.5).
    auto written = [&](TypeExpr *te, const char *what) -> TypeExpr * {
        if (!te) return nullptr;
        auto t = Subst(te);
        ValidateType(t, x->line, VT_LOCAL);
        if (!IsIntT(t) || IsIndexOpt(t))
            Error(x, cat("a for loop's ", what, " takes an integer type, not ", TypeStr(t)));
        return t;
    };
    auto vartype = written(x->vartype, "binder");
    auto idxtype = written(x->idxtype, "index binder");
    // A counter synthesized by the loop has no user-written conversion
    // that establishes its index or bound type (§3.11).
    auto covers = [&](TypeExpr *t, int64_t count) {
        auto at = t->ix->arr->type;
        return at && IsArrayKind(at, A_FIXED) && count <= ArraySize(at->arr) + t->ix->upto;
    };
    // The end of a range, or a count, that is one past the binder's largest
    // value: a literal one, whose loop visits every value of a type narrower
    // than 64 bits with a counter of i64 (`for i: u8 in 0..256`). An end
    // naming anything is none, and is not evaluated: ConstIntValue would fold
    // the global of each name, which a local, a type parameter or a nested
    // function of the name may hide, and fail where the end's own check, as
    // any expression's, leaves a named constant's arithmetic to run time
    // (§6.2): a signed overflow in `0..J * J`, a division by zero in
    // `10 / Z`.
    auto pastend = [&](Node *end) {
        if (IntBits(vartype->intstorage) >= 64) return false;
        auto named = false;
        ConstExprNames(end, nullptr, [&](Ident *, const char *) { named = true; });
        Val c;
        bool literal;
        set<VarDecl *> visiting;
        return !named && ConstIntValue(end, c, literal, visiting) && literal && !c.uns &&
               c.ival == IntRange(vartype->intstorage).second + 1 &&
               (!IsIndexT(vartype) || covers(vartype, c.ival));
    };
    if (auto r = Is<RangeExpr>(x->iter)) {
        x->iterkind = IK_RANGE;
        if (x->byref) Error(x, "cannot iterate an integer range by reference");
        if (vartype) {
            // The bounds are values of the binder's type, a constant adapting
            // as at any typed destination (§3.1), and the loop counts at it.
            CheckValue(r->lo, vartype);
            if (pastend(r->hi)) {
                CheckIntAny(r->hi);
                r->exprtype = r->hi->exprtype = ast.inttypes[IS_I64];
            } else {
                CheckValue(r->hi, vartype);
                r->exprtype = vartype;
            }
            bindtype = vartype;
        } else {
            auto lo = CheckIntAny(r->lo);
            auto hi = CheckIntAny(r->hi);
            // Bounds of one array's index or bound types: every value the
            // binder takes is below the end, so at most the array's
            // length, and is an index of it (§3.11).
            auto lot = r->lo->exprtype, hit = r->hi->exprtype;
            auto arr = IsIndexT(lot) && IsIndexT(hit) && lot->ix->arr == hit->ix->arr
                           ? lot->ix->arr : nullptr;
            auto ct = UnifyNumeric(r, T_DOTDOT, lo, hi, lo.type, hi.type);
            RetypeOperands(r->lo, r->hi, lo, hi, ct);
            r->exprtype = ct;
            bindtype = ct;
            if (arr && IsIntT(ct) && IsUnsigned(ct->intstorage))
                bindtype = ast.IndexTypeOf(ct->intstorage, arr, false, x->line);
        }
    } else {
        auto iv = CheckV(x->iter, nullptr);
        NoUntypedEmptyArray(iv, x->iter, "a for loop");
        NoTemporaryLiteral(x->iter, iv.type);
        x->iter->exprtype = iv.type;
        auto t = iv.type;
        iterprov = iv;
        intemp = TempContents(iv, contents);
        if (t->kind == TY_REF && !t->ref->optional) {
            t = t->ref->sub;  // Iterate through refs.
            iterprov.ClearReads();   // As DerefLValue.
            if (t->kind == TY_SLICE) {
                iterprov = SlotView(iv, t);
                ParSlotLoaded(iv, iterprov, x->iter);
            }
        }
        t = LoadType(t);
        RequireComplete(t, x->line);
        if (IsIndexOpt(t)) OptIndexError(x->iter, t);
        if (IsIntT(t)) {
            x->iterkind = IK_COUNT;
            if (x->byref) Error(x, "cannot iterate an integer count by reference");
            // A count reads a reference as its pointee (§3.8); a sequence
            // keeps the reference, the loop iterating it where it lies.
            auto nv = DecayRef(iv);
            x->iter->exprtype = nv.type;
            // A count of an index or bound type: each value is below it.
            bindtype = t->ix ? ast.IndexTypeOf(t->intstorage, t->ix->arr, false, x->line) : t;
            if (vartype) {
                // The count is the end of the range from 0, as above.
                if (!pastend(x->iter)) {
                    MustFit(nv, x->iter, vartype);
                    if (nv.litint) RetypeBranches(x->iter, vartype);
                    x->iter->exprtype = vartype;
                }
                bindtype = vartype;
            }
        } else if (t->kind == TY_ARRAY || t->kind == TY_SLICE) {
            if (vartype)
                Error(x, cat("an array's element binds at its element type; a type on a for "
                             "loop's binder is for an integer range or count"));
            auto elem = t->kind == TY_ARRAY ? t->arr->sub : t->sub;
            elemtype = elem;
            if (x->par && ClassOf(elem) != SC_FIXED)
                Error(x, cat("a ", ParName(x), " walks fixed-size elements only, which its "
                             "iterations take by index (§11.3): ", TypeStr(t), " is sequential"));
            if (x->par && HasRelRefT(elem))
                Error(x, cat("elements holding relative references are not supported in a ",
                             ParName(x), " yet"));
            if (intemp) NoRelRefTempRead(x->iter, t, elem);
            x->iterkind = t->kind == TY_ARRAY ? IK_ARRAY : IK_SLICE;
            seqview = t->kind == TY_SLICE || iv.throughload;
            // Non-fixed elements bind by reference either way (§4.1).
            if (x->byref && ClassOf(elem) != SC_FIXED && !InGenericCode()) {
                Warn(x, "redundant &: elements of this type bind by reference without it "
                        "(§4.1)");
            }
            byref = x->byref || ClassOf(elem) != SC_FIXED;
            // An element that is itself a reference binds as the one it holds
            // either way, there being no references to references (§3.8).
            if (byref && elem->kind != TY_REF) {
                bindtype = ast.RefTo(elem, x->line);
            } else {
                // An element that *is* a relative reference loads as a
                // plain one, exactly as indexing it does; only a value
                // with relative references *inside* it cannot be copied
                // out of the root they are measured against (§3.9).
                if (HasRelRefT(elem) && elem->kind != TY_REF)
                    FixError(x, "elements containing relative references require the "
                                "&x binding form (copies are not supported)", x->var, true);
                bindtype = LoadType(elem);
            }
            // An element holding a linear value is not copied out of the array
            // (§5.5): a struct of them binds by
            // reference, and a handle as the borrow of it, its plain type.
            if (HoldsLinear(elem)) {
                if (!elem->lq) {
                    if (!byref)
                        FixError(x, cat("elements holding linear values (", TypeStr(elem), ") are not "
                                        "copied: bind them by reference, as for &", x->var, " in ..."),
                                 x->var, true);
                } else if (byref && elem->kind != TY_REF) {
                    Error(x, cat("a linear value's slot is not bound by reference: `for ", x->var,
                                 " in ...` borrows each ", TypeStr(elem),
                                 ", and take() or pop() moves one out"));
                } else {
                    bindtype = ast.BorrowedOf(bindtype);
                }
            }
        } else {
            Error(x, cat("cannot iterate a value of type ", TypeStr(t)));
        }
        // An index binder's type holds every index the sequence can have: a
        // fixed-size or static-capacity array's length bounds them, anything
        // else's only the largest length there is (§10.4).
        if (idxtype && (x->iterkind == IK_ARRAY || x->iterkind == IK_SLICE)) {
            auto len = MAX_VALUE_SIZE;
            if (t->kind == TY_ARRAY &&
                (t->arr->akind == A_FIXED || (t->arr->akind == A_LIMITED && t->arr->sizeexpr)))
                len = ArraySize(t->arr);
            if (len > 0 && !FitsIntStorage(len - 1, false, idxtype->intstorage))
                Error(x, cat("an index into ", TypeStr(t), " can reach ",
                             len == MAX_VALUE_SIZE ? string("2^48 - 1") : cat(len - 1),
                             ", which ", TypeStr(idxtype), " does not hold; bind the index as "
                             "an i64 and convert it with `as` (§6.5)"));
            if (IsIndexT(idxtype) && !covers(idxtype, len) &&
                !(IsArrayKind(t, A_GROW) && iterprov.Exact() && iterprov.Root() == idxtype->ix->arr))
                Error(x, cat("the loop's index is not known to be a ", TypeStr(idxtype),
                             "; bind it as an i64 and convert it with `as` (§3.11)"));
        }
    }
    if (idxtype && x->iterkind != IK_ARRAY && x->iterkind != IK_SLICE)
        Error(x, "the index of a range or count counts its iterations as an i64; a type on "
                 "the loop's binder gives the values their type");
    // A slice element bound by value, or a reference one however it is
    // bound, was read out of the array: it is as writable as its slot says
    // (§9.5), and where it points follows the read-back rule, not the
    // array's own root. The read-back is made in each pass of the loop, so
    // what a holder of the activation's holds is what the passes before
    // stored there too, which the elements later iterations read may be.
    auto readback = IsRefOrSlice(bindtype) && elemtype && (!byref || elemtype->kind == TY_REF);
    if (readback) iterprov.writable = SlotLoadWritable(elemtype, iterprov.writable);
    auto seqprov = iterprov;
    // The references on the path to a sequence walked in place are loaded
    // again before every iteration (§6.5), so an optional variable there
    // must still be narrowed where the body leads back to the head.
    VarDef *pathopt = nullptr;
    if (x->iterkind == IK_ARRAY || x->iterkind == IK_SLICE) {
        auto unwrap = [](Node *n) {
            auto u = Is<Unary>(n);
            if (u && u->op == T_BITAND &&
                (Is<Ident>(u->child) || Is<Dot>(u->child) || Is<Index>(u->child)) &&
                u->child->exprtype && u->child->exprtype->kind != TY_REF)
                return u->child;
            return n;
        };
        auto p = unwrap(x->iter);
        for (;;) {
            if (auto d = Is<Dot>(p)) p = unwrap(d->obj);
            else if (auto ix = Is<Index>(p)) p = unwrap(ix->obj);
            else break;
        }
        if (auto id = Is<Ident>(p); id && id->vdef && id->vdef->narrowed &&
                                    IsOptional(id->vdef->type))
            pathopt = id->vdef;
    }
    auto head = SaveFlow();
    BeginFillLoop(x);
    auto sc = CheckLoopPasses(x, head, [&] {
        if (pathopt && !pathopt->narrowed)
            Error(x->iter, cat("optional value must be narrowed (if/guard/assert) before use: "
                               "the loop reads ", pathopt->name, " again before every "
                               "iteration, and its body may rebind it (§6.5)"));
        ParScope ps(*this, x);
        if (readback) {
            auto slotread = SlotReadable(elemtype);
            iterprov.byteview = LoadsByteView(seqprov, elemtype);
            auto rb = ReadBackRoot(elemtype, seqprov, iterprov.byteview,
                                   intemp ? &contents : nullptr, slotread, true);
            iterprov.TakeAlts(rb);
            for (auto &a : iterprov.alts) a.slotread = slotread;
            iterprov.throughload = true;
            NoteLoaded(iterprov, x->iter);
        }
        auto vd = NewVar(x->var, bindtype, x->line, false, x->vdef);
        vd->assigned = vd->maybeassigned = true;
        vd->copybind = (x->iterkind == IK_ARRAY || x->iterkind == IK_SLICE) && !byref;
        vd->copywritable = vd->copybind && iterprov.writable && !elemtype->cq;
        vd->parindex = x->par && (x->iterkind == IK_RANGE || x->iterkind == IK_COUNT);
        if (!IsRefOrSlice(bindtype) && HoldsPlainRef(bindtype)) {
            // A holder element copied out: its contents are the array's, and
            // its source the one container it lies in, as a holder read out
            // of an element's are (ContainerRead); the copy is a store the
            // loop makes.
            Roots held = intemp ? contents.roots : HeldAt(iterprov, true);
            if (!intemp)
                for (auto &a : held.alts) a.slotread = true;
            Saved<Node *> fit(fitnode, x);
            RecordStore(vd, held, LoadsByteView(iterprov, bindtype), nullptr,
                        intemp ? contents.from : HolderSource(iterprov));
        }
        if (IsRefOrSlice(bindtype)) BindProv(vd, iterprov);
        x->vdef = vd;
        if (!x->idxvar.empty()) {
            auto idx = NewVar(x->idxvar, idxtype ? idxtype : ast.inttypes[IS_I64], x->line,
                              false, x->idxdef);
            idx->assigned = idx->maybeassigned = true;
            idx->parindex = x->par != 0;
            x->idxdef = idx;
        }
        auto &fl = cur.fillloops.back();
        fl.binder = fl.lo == fl.hi ? nullptr : elemtype ? x->idxdef : vd;
        fl.needs.clear();
        // In a coroutine's body, what the loop counts with is variables of
        // its own, which a yield in the body keeps with the binders.
        if (x->iterkind == IK_RANGE) CoroForVars(x, x->iter->exprtype, x->iter->exprtype);
        else if (x->iterkind == IK_COUNT) CoroForVars(x, x->iter->exprtype, x->iter->exprtype);
        else CoroForVars(x, ast.inttypes[IS_I64], nullptr);
        // The loop's own sequence: iteration i owns its element, which a
        // `for &x` hands out to write.
        if (ps.pb && (x->iterkind == IK_ARRAY || x->iterkind == IK_SLICE)) {
            // &a walks a itself. Only a path of fields from one variable
            // is known apart from its sibling fields: a[0] as a sequence
            // and a[i] in the body may reach the same row.
            auto path = x->iter;
            if (auto u = Is<Unary>(path); u && u->op == T_BITAND) path = u->child;
            auto p = path;
            while (auto d = Is<Dot>(p)) p = d->obj;
            auto id = Is<Ident>(p);
            auto o = ParOwned(*ps.pb, id ? id->vdef : nullptr, path, seqprov, seqview, x->iter);
            o->seq = true;
            if (byref) {
                o->written = true;
                // What a marked loop around this one has captured is written
                // through the binder only where the sequence was writable
                // there, which is where an iteration of that loop owns it.
                EachParBody([&](ParBody &b, size_t) {
                    if (&b != ps.pb && !seqprov.writable) return;
                    for (auto &a : seqprov.alts) {
                        if (!a.root || IsTemp(a.root) || (&b != ps.pb && b.locals.count(a.root)))
                            continue;
                        b.written.insert(a.root);
                        if (&b == ps.pb) continue;
                        for (auto &bo : b.owned)
                            for (auto &ob : bo.roots.alts) bo.written = bo.written || ob.root == a.root;
                    }
                });
            }
        }
        CheckLoopBody(x->body);
        if (ps.pb) CheckParBody(x, *ps.pb);
    });
    EndFillLoop(sc);
    JoinBreakFlow(sc, true);
    LinearAgree(x, "loop");
}

inline int TypeCheck::RealFrameIndex() {
    for (auto i = (int)frames.size() - 1; i >= 0; i--)
        if (!frames[i].isfunval) return i;
    return 0;
}

inline int TypeCheck::FindBreakScope(bool forcontinue) {
    for (auto i = (int)scopes.size() - 1; i >= frames.back().scopebase; i--) {
        if (scopes[i].kind == SK_LOOP) return i;
        if (!forcontinue && scopes[i].kind == SK_BLOCK) return i;
        if (scopes[i].kind == SK_FN) break;
        if (scopes[i].kind == SK_EXPANSION) return -2;
        if (scopes[i].kind == SK_DEFER) return -3;
    }
    return -1;
}

// A break or continue with no loop of its own between it and the defer body
// it is in (§6.6): the construct it would leave is outside the body.
inline void TypeCheck::JumpLeavesDefer(Node *at, const char *what) {
    Error(at, cat(what, " cannot leave a defer body (§6.6)"));
}

inline void TypeCheck::CheckBreak(Break *b) {
    auto si = FindBreakScope(false);
    if (si == -2) Error(b, "break cannot cross a const for expansion boundary");
    if (si == -3) JumpLeavesDefer(b, "break");
    if (si < 0) Error(b, "break outside of a loop or block");
    if (auto pb = CurParBody(); pb && si <= pb->loopscope)
        Error(b, cat("break cannot leave the body of a ", ParName(pb->loop),
                     ": every iteration runs, in any order (§11.3)"));
    if (b->val) {
        if (!Is<LoopExpr>(scopes[si].node) && !Is<EarlyBlock>(scopes[si].node))
            Error(b, "break with a value exits loop/block only");
        if (scopes[si].valuelessbreak)
            Error(b, "this construct mixes valueless and valued breaks");
        // Later breaks agree with the first; the first constructs into the
        // type the construct is expected to have, as its tail value does. A
        // first break's value that joins branches as a slice settles no type
        // yet (JoinBranches), and neither do integer constants or floats of
        // literals, which adapt to what a later break gives (§6.4). Where the
        // construct has no destination type, a reference or slice that
        // agrees with the first is stored nowhere by that: what receives the
        // construct's value judges it.
        auto be = scopes[si].breakexpected;
        auto prior = scopes[si].breakvalue;
        auto agree = scopes[si].breaktype && !prior.joinslice && !prior.litint &&
                     !prior.flexint && !prior.litfloat;
        auto expected = agree ? prior.type : be;
        auto unstored = agree && CopiesBranch(be) && IsRefOrSlice(expected);
        Val v;
        {
            // The break is a statement, but its value is the construct's.
            PathScope ps(*this, scopes[si].onargpath ? b->val : nullptr);
            JoinPathScope js(*this, scopes[si].onjoinpath ? b->val : nullptr);
            FlagScope rs(inreturn, scopes[si].inreturn);
            DestScope ds(*this, unstored ? Dest {} : scopes[si].breakdest);
            v = CheckValue(b->val, expected, false, CopiesBranch(be));
        }
        DeferShrinksLeaving(b, si);
        DeferShrinksAtExit(b->val, v, expected ? expected : v.type, si, "break with");
        // The construct's value is a new one: the break's type and what its
        // references point at, never the operand's storage or literal form,
        // but for a number's: an integer constant, or a float of literals,
        // adapts as a branch's does (§6.4), relying on the named constants
        // it was read from (RelyOnNamed).
        Val exit;
        exit.SetProv(v);
        exit.type = v.type;
        if (FlexConsts(v, exit.litlo, exit.lithi)) {
            exit.flexint = v.flexint;
            exit.litint = !v.flexint;
            exit.nonneg = exit.litint && exit.litlo >= 0;
        }
        exit.litfloat = LitFloat(v);
        exit.constfrom = v.constfrom;
        exit.isnull = v.isnull;
        exit.someindex = v.someindex;
        exit.contents = v.contents;
        exit.holderset = v.holderset;
        exit.holderfrom = v.holderfrom;
        exit.storagebranches = v.storagebranches;
        exit.isvarint = v.isvarint;
        exit.implicitcopy = v.implicitcopy;
        exit.refcopies = v.refcopies;
        exit.joinslice = v.joinslice;
        exit.joinhasslice = v.joinhasslice;
        exit.joinat = v.joinat;
        exit.joina = v.joina;
        exit.joinb = v.joinb;
        exit.fnv = v.fnv;  // Which function it names, as static as its type (§7.6).
        // Nothing after the break can complete a [] that took no element type
        // here: the construct's value does not carry the literal form.
        if (v.emptyarr) Error(b->val, "cannot infer array element type");
        // Checking the value opened and closed scopes of its own, so the
        // construct's scope is addressed afresh rather than through a
        // reference taken before.
        auto &sc = scopes[si];
        sc.breakvalue = JoinBranches(sc.breakvalue, sc.breaktype != nullptr, exit, true, b, true,
                                     sc.onjoinpath);
        if (!sc.breaktype) sc.breaktype = v.type;
        if (auto e = Is<EarlyBlock>(sc.node)) e->breaks.push_back(b);
        else if (auto l = Is<LoopExpr>(sc.node)) l->breaks.push_back(b);
    } else {
        auto &sc = scopes[si];
        if (sc.breaktype)
            Error(b, "this construct mixes valueless and valued breaks");
        sc.valuelessbreak = true;
        DeferShrinksLeaving(b, si);
    }
    RequireLinearConsumed(scopes[si].varbase, b, "this break", nullptr);
    RunLinearClaims(si);
    RunDeferKills(si);
    NoteBreak(si);
    reachable = false;
}

// A break out of the loop or block of scope si: where it can be reached,
// the construct exits in what holds here too.
inline void TypeCheck::NoteBreak(int si) {
    auto &sc = scopes[si];
    if (!reachable) return;
    sc.hasbreak = true;
    sc.breakflow = sc.breakflows ? JoinFlow(sc.breakflow, SaveFlow()) : SaveFlow();
    sc.breakflows = true;
}

// Leaves the flow after a loop or block as the join of every exit of it
// that can be taken (§4.4, §3.8): its breaks, and its own exit where
// `ownexit` says it has one, which is what holds now -- the end of a
// block's text, a while's condition found false, a for's head. A `loop`
// has none.
inline void TypeCheck::JoinBreakFlow(const Scope &sc, bool ownexit) {
    if (!sc.breakflows) return;
    if (ownexit) MergeFlow(SaveFlow(), sc.breakflow);
    else RestoreFlow(sc.breakflow);
}

// A continue is a back edge of its loop: what holds here joins what the
// next iteration starts in (CheckLoopPasses).
inline void TypeCheck::CheckContinue(Node *n) {
    auto si = FindBreakScope(true);
    if (si == -2) Error(n, "continue cannot cross a const for expansion boundary");
    if (si == -3) JumpLeavesDefer(n, "continue");
    if (si < 0) Error(n, "continue outside of a loop");
    DeferShrinksLeaving(n, si);
    RequireLinearConsumed(scopes[si].varbase, n, "this continue", nullptr);
    RunLinearClaims(si);
    if (auto pb = CurParBody(); pb && si < pb->loopscope)
        Error(n, cat("continue cannot leave the body of a ", ParName(pb->loop), " (§11.3)"));
    RunDeferKills(si);
    auto &sc = scopes[si];
    sc.backedge = sc.backedges ? JoinFlow(sc.backedge, SaveFlow()) : SaveFlow();
    sc.backedges = true;
    reachable = false;
}

// ------------------------------------------------------------------
// `defer` (§6.6).

// The body is checked where it is written, as a block of its own in a
// scope that marks it (SK_DEFER). It names what is declared before it,
// which is what every exit of the block has run past. Of the flow facts
// here, definite assignment holds at every exit too, and so does the
// narrowing of a plain `let`; a `var`'s or linear `let`'s narrowing may have
// been undone by an assignment, take(), or replace() between here and an exit,
// so the body is checked without it.
// The body itself assigns nothing as far as the code after it can tell:
// it runs at the exits, after the last read in the block, so the flow
// after the statement is the flow before it, a body that cannot complete
// included. Its effects on storage -- stores, growths, shrinks -- are
// recorded like any statement's. A later binding can change what the
// body does, so exits also judge it with the bindings there.
// Leaving the body is rejected where the jump is written (CheckReturn,
// FindBreakScope); what it may call, and whether it names the function's
// named result, are checked once every specialization is known
// (CheckDefers).
inline void TypeCheck::CheckDefer(Defer *d) {
    auto &real = CurRealFrame();
    if (frames.back().isdefault || !real.sf || !real.spec)
        Error(d, "defer outside of a function: a global initializer has no scope exit (§6.6)");
    real.spec->hasdefer = true;
    auto &ds = defershrinks[d];
    // Keep the syntax before implicit conversions and call arguments
    // are inserted, including across a loop's successive passes.
    auto body = ds.body ? ds.body : (Block *)d->body->Clone(ast);
    ds = {};
    ds.body = body;
    defermentions.erase(d);
    auto vars0 = (int)vars.size();
    auto events0 = storeevents.size();
    auto saved = SaveFlow();
    auto linearbefore = SaveLinear();
    set<VarDef *> unnarrows, linearops;
    {
        Saved<vector<BlockPos>> positions(blockpos, blockpos);
        if (!blockpos.empty()) blockpos.back().pending = blockpos.back().idx;
        Saved<set<VarDef *> *> du(deferunnarrows, &unnarrows);
        Saved<set<VarDef *> *> dl(deferlinear, &linearops);
        CheckDeferBody(d, d->body, saved);
    }
    ds.vars = vars0;
    ds.fns = (int)localfns.size();
    ds.events = { events0, storeevents.size() };
    for (auto v : defermentions[d])
        if (v->type && !v->linear && (IsRefOrSlice(v->type) || HoldsPlainRef(v->type)))
            ds.bindings.push_back(EnvReadOf(v));
    if (!ds.bindings.empty()) {
        ds.entry = saved;
        ds.original = ds.list;
    }
    // A defer in this one's body runs within it, so what it un-narrows and
    // what it does to a linear variable this body does as well.
    if (deferunnarrows) deferunnarrows->insert(unnarrows.begin(), unnarrows.end());
    if (deferlinear) deferlinear->insert(linearops.begin(), linearops.end());
    // A linear variable the body consumes, takes or replaces it claims
    // (§5.5), whether it holds a value here or is
    // empty: every exit of the block the defer is written in then releases
    // it, and until one does the code after the defer may borrow it but not
    // move it on, which would leave the handle's bits for the body to release
    // again. The body runs after that code, so it must leave the variable
    // holding nothing.
    vector<VarDef *> claimed;
    for (auto &[v, before] : linearbefore.vars) {
        if (!v->linear || (!linearops.count(v) && v->lin.state == before.state)) continue;
        if (reachable && (v->lin.state == LS_HELD || v->lin.state == LS_MIXED))
            Error(d, cat(v->name, " may hold a value when the defer body ends, and nothing at the "
                         "exits runs after it to release that: a defer that takes, replaces or "
                         "assigns a linear variable must leave it empty or consumed"));
        if (before.state == LS_HELD || before.state == LS_EMPTY) claimed.push_back(v);
    }
    RestoreFlow(saved);
    RestoreLinear(linearbefore);
    for (auto v : claimed) {
        v->lin.state = LS_CLAIMED;
        v->lin.claim = scopes.back().serial;
        v->lin.at = d;
        scopes.back().linearclaims = true;
    }
    if (!d->linearguard) {
        scopes.back().hasdefer = true;
        scopes.back().deferline = d->line;
    }
    for (auto v : unnarrows) scopes.back().deferkills.push_back(v);
    d->exprtype = ast.voidtype;
}

// Leaving the scopes from `fromscope` in runs their defers, so a variable
// one may un-narrow is not narrowed in the code that runs next: after the
// block, after the loop a break leaves, or at the next iteration. Only the
// rest of the defer's own block runs before its body (CheckDefer).
inline void TypeCheck::RunDeferKills(int fromscope) {
    for (auto i = fromscope; i < (int)scopes.size(); i++)
        for (auto v : scopes[i].deferkills) v->narrowed = nullptr;
}

// The scope of the innermost defer body the code being checked is written
// in: one of the scopes of its frame, or of the frames it is lexically in
// through function values; -1 for none. A nested named function's own scopes
// end the chain, since its returns and loops are its own.
inline int TypeCheck::DeferDepth() {
    for (auto fi = (int)frames.size() - 1; fi >= 0;) {
        auto hi = fi + 1 < (int)frames.size() ? frames[fi + 1].scopebase : (int)scopes.size();
        for (auto i = hi - 1; i >= frames[fi].scopebase; i--)
            if (scopes[i].kind == SK_DEFER) return i;
        if (!frames[fi].isfunval) break;
        fi = frames[fi].lexframe;
    }
    return -1;
}

inline bool TypeCheck::InDeferBody() {
    return DeferDepth() >= 0;
}

// A use of v in the code being checked: for each defer body the use is
// lexically in -- through function values and nested named functions,
// whose bodies may name the variables of the function they are written in
// -- that v is declared outside of, v is one of what the body names
// (CheckDefers). The frames between a function value's and the one it is
// written in are the call it runs under, whose scopes are not lexically
// around it.
inline void TypeCheck::NoteDeferMention(VarDef *v) {
    for (auto fi = (int)frames.size() - 1; fi >= 0; fi = frames[fi].lexframe) {
        auto hi = fi + 1 < (int)frames.size() ? frames[fi + 1].scopebase : (int)scopes.size();
        for (auto i = hi - 1; i >= frames[fi].scopebase && i >= Depth(v); i--) {
            if (scopes[i].kind != SK_DEFER) continue;
            auto &m = defermentions[(Defer *)scopes[i].node];
            if (find(m.begin(), m.end(), v) == m.end()) m.push_back(v);
        }
    }
}

// A shrink in the code being checked, for each defer body it is lexically
// in, as NoteDeferMention finds them, and, in a function value's body, for
// each one open in the activation running it, which the body runs in the
// middle of (§7.6): the body runs at an exit of its block, after the value
// that exit carries out is complete. A grow-only shrink of an array declared
// before the defer, which GrowOnlyShrinkAt judged with `op` .. `viaclass`, is
// judged again at those exits.
inline void TypeCheck::NoteDeferShrink(VarDef *root, TypeExpr *bound, bool growonly,
                                       const string &op, const string &what, TypeExpr *arr,
                                       bool viaclass) {
    if (!root) return;
    auto note = [&](int i) {
        if (scopes[i].kind != SK_DEFER) return;
        auto &v = defershrinks[(Defer *)scopes[i].node].list;
        DeferShrink s { root, bound, growonly, !op.empty() && RootDepth(root) <= i,
                        op, what, arr, viaclass };
        if (find(v.begin(), v.end(), s) == v.end()) v.push_back(s);
    };
    for (auto fi = (int)frames.size() - 1; fi >= 0; fi = frames[fi].lexframe) {
        auto hi = fi + 1 < (int)frames.size() ? frames[fi + 1].scopebase : (int)scopes.size();
        for (auto i = hi - 1; i >= frames[fi].scopebase; i--) note(i);
    }
    auto fi = (int)frames.size() - 1;
    if (!frames[fi].isfunval) return;
    while (fi > 0 && frames[fi].isfunval) fi--;
    for (auto i = frames[fi].scopebase; i < (int)scopes.size(); i++) note(i);
}

inline void TypeCheck::CheckDeferBody(Defer *d, Block *body, const FlowState &entry) {
    for (auto &e : entry.locals)
        if (e.var->isvar || e.var->linear) e.var->narrowed = nullptr;
    for (auto v : narrowedglobals)
        if (v->isvar || v->linear) v->narrowed = nullptr;
    PushScope(SK_DEFER, d);
    {
        Saved<int> db(deferbodies, deferbodies + 1);
        CheckBlockVal(body, nullptr, false);
    }
    PopScope();
}

// The names and narrowing in a deferred body are its declaration's, but
// a reference it uses can have been rebound since. Recheck those bodies
// with the new bindings, including stores made by a defer that ran first.
// Keep the checked tree that code generation uses independent of this exit.
inline void TypeCheck::RecheckDefer(Defer *d, DeferShrinks &ds) {
    auto flow = SaveFlow();
    {
        Saved<vector<VarDef *>> vs(vars, { vars.begin(), vars.begin() + ds.vars });
        Saved<decltype(localfns)> fs(localfns, { localfns.begin(), localfns.begin() + ds.fns });
        RestoreFlow(ds.entry);
        cur.kills = flow.kills;
        // As for an expansion, a nested declaration has its own captures
        // and specializations. There are no expansion bindings to substitute.
        Block *copy;
        {
            ExpansionClone ctx;
            ctx.trace = ds.body->expansiontrace;
            Saved<ExpansionClone *> clone(ast.expansionclone, &ctx);
            copy = (Block *)ds.body->Clone(ast);
        }
        ds.list.clear();
        CheckDeferBody(d, copy, ds.entry);
    }
    RestoreFlow(flow);
}

// An exit runs the deferred bodies of the scopes from `from` on, last
// registered first. Only earlier bodies remain live during each one.
// Where the bindings have not changed, the recorded grow-only shrinks
// still need judging against stores made since the defer (§5.1, §6.6).
inline void TypeCheck::DeferShrinksLeaving(Node *at, int from) {
    if (defershrinks.empty() || blockpos.empty() || blockpos.back().scopeidx < from) return;
    if (none_of(scopes.begin() + from, scopes.end(), [](const Scope &s) { return s.hasdefer; }))
        return;
    // A return's operands are complete. DeferShrinksAtExit judges the
    // returned values themselves, including conversions to copies.
    optional<Saved<vector<PathEntry>>> path;
    if (Is<Return>(at)) path.emplace(cur.nodepath, vector<PathEntry> {});
    Saved<vector<BlockPos>> positions(blockpos, blockpos);
    for (auto k = blockpos.size(); k-- > 0;) {
        if (blockpos[k].scopeidx < from) break;
        auto &stmts = blockpos[k].block->stmts;
        for (auto j = min(blockpos[k].idx, stmts.size()); j-- > 0;) {
            auto d = Is<Defer>(stmts[j]);
            auto it = d ? defershrinks.find(d) : defershrinks.end();
            if (it == defershrinks.end()) continue;
            auto &ds = it->second;
            blockpos[k].pending = j;
            Saved<pair<size_t, size_t>> se(laterevents, ds.events);
            if (any_of(ds.bindings.begin(), ds.bindings.end(),
                       [&](const EnvRead &b) { return !EnvIs(b.var, b); })) {
                RecheckDefer(d, ds);
                continue;
            }
            if (!ds.bindings.empty()) ds.list = ds.original;
            Saved<int> sv(scanvarsend, ds.vars);
            for (auto &s : ds.list)
                if (s.atexits)
                    GrowOnlyShrinkAt(at, s.op, s.root,
                                     cat(s.what, " on leaving the block (the defer at ",
                                         Where(d->line), ")"),
                                     s.bound, s.arr, s.viaclass);
        }
        blockpos[k].pending = 0;
    }
}

// A value an exit carries out of the scopes from `from` on, a return's, a
// block's tail or a break's, is complete before the defer bodies registered
// in the blocks it leaves run (§6.6). Of type t, a reference or slice in it
// may not point into an array one of those bodies shrinks (§5.1, §5.2), as
// a variable used after the shrink may not.
inline void TypeCheck::DeferShrinksAtExit(Node *at, const Val &v, TypeExpr *t, int from,
                                          const char *exit) {
    if (defershrinks.empty() || !t) return;
    auto isrs = IsRefOrSlice(t);
    if (!isrs && !HoldsPlainRef(t)) return;
    auto roots = isrs ? v.AsRoots() : ContentsOf(v);
    auto pointee = isrs ? PointeeOf(t) : nullptr;
    for (auto &bp : blockpos) {
        if (bp.scopeidx < from) continue;
        auto &stmts = bp.block->stmts;
        for (size_t j = 0; j < bp.idx && j < stmts.size(); j++) {
            auto d = Is<Defer>(stmts[j]);
            if (!d) continue;
            auto it = defershrinks.find(d);
            if (it == defershrinks.end()) continue;
            for (auto &s : it->second.list) {
                if (!ShrinkMayFree(s.root, s.bound, s.growonly, pointee, v.byteview)) continue;
                auto into = roots.Any([&](const RootAlt &a) {
                    // An exact null root is static data, an inexact one
                    // the globals' depth.
                    if (!a.root) return !a.exact && Depth(s.root) <= 0;
                    if (DifferentComponents(a.root, a.exact || a.projected, s.root, !s.bound))
                        return false;
                    return a.root == s.root || (!a.exact && Depth(a.root) >= Depth(s.root));
                });
                if (into)
                    Error(at, cat("cannot ", exit, " a value that may point into ", s.root->name,
                                  ": the defer at ", Where(d->line), " shrinks it once the value "
                                  "is complete (§5.1, §6.6)"));
            }
        }
    }
}

// Checked once every specialization is: what a defer body calls, and what
// it names of its function's result.
//
// A body runs on the propagation path of a `return ... from`, in the
// epilogue of a frame the return passes through, while the return's
// discriminant and values are in the thread-locals every such return
// uses (§7.9, implementation.md §6.6). Any long-distance return machinery
// running then would disturb them: a throw of its own, and also one it
// catches internally, whose catch clears the discriminant in flight. So the
// body may not call a specialization that performs or propagates one
// (FnSpec::needs), one that catches one (a callee of which has it as a
// target), or one that calls either, transitively: one flag per
// specialization, a fixpoint over the call graph, which inside a recursive
// cycle is settled as every member's is. A site written in the body itself
// was rejected as it was checked (CheckReturn).
//
// A local the function returns by name is built at its result destination
// (§7.3, NamedResultOf): after `return x` its bytes are the caller's value
// and its count is recorded, so a body that then grows it would hand the
// caller a value its count does not describe, and a read after another
// return moved its value over the local sees the local's old count. The
// body may not name such a local at all, reads included, which keeps the
// rule one the reader can apply without the placement analysis, nor any
// reference, slice or holder that may lead to it anywhere in the function.
// What the body names itself, the function values written in it included,
// was recorded as it was checked
// (NoteDeferMention); what a nested function it calls names, or a named
// function it passes as a value, is in that callee's record of the
// variables outside its activation (FnSpec::envreads), which is complete
// however the callee was reached, a reuse of its check included.
inline void TypeCheck::CheckDefers() {
    vector<FnSpec *> withdefers;
    for (auto sp : ast.fnspecs)
        if (sp->hasdefer && sp->body && !sp->failed) withdefers.push_back(sp);
    if (withdefers.empty()) return;
    // The callees of every body, then the flag: the callee each
    // specialization gets the machinery through, or itself where it has a
    // site or propagates.
    unordered_map<FnSpec *, vector<FnSpec *>> callees;
    unordered_map<FnSpec *, FnSpec *> rfvia;
    auto add = [&](vector<FnSpec *> &to, FnSpec *k) {
        if (k && find(to.begin(), to.end(), k) == to.end()) to.push_back(k);
    };
    function<void(Node *, vector<FnSpec *> &)> collect = [&](Node *n, vector<FnSpec *> &to) {
        if (!n) return;
        if (auto c = Is<Call>(n)) {
            if (c->builtin < 0) add(to, c->spec);
            for (auto k : c->dispatch) add(to, k);
            for (auto &[t, k] : c->fmtspecs) add(to, k);
        }
        RunChildren(n, [&](Node *ch) { collect(ch, to); });
    };
    for (auto sp : ast.fnspecs) {
        if (!sp->body) continue;
        collect(sp->body, callees[sp]);
        if (!sp->needs.empty()) rfvia[sp] = sp;
    }
    for (auto changed = true; changed;) {
        changed = false;
        for (auto &[sp, ks] : callees) {
            if (rfvia.count(sp)) continue;
            for (auto k : ks) {
                if (!rfvia.count(k)) continue;
                rfvia[sp] = k;
                changed = true;
                break;
            }
        }
    }
    for (auto sp : withdefers) {
        // A fixed-size result is copied out at the return (CodeGen::DetectNrvo).
        vector<const VarDef *> named;
        for (size_t j = 0; j < sp->rets.size(); j++)
            if (ClassOf(sp->rets[j]) != SC_FIXED)
                if (auto v = goose::NamedResultOf(sp->body, sp->sf, sp->rets.size(), j))
                    named.push_back(v);
        // The defers may change any other local once a return has copied it,
        // so none becomes a named result by what the optimizer removes.
        for (auto st : sp->body->stmts)
            if (auto vd = Is<VarDecl>(st))
                for (auto d : vd->defs)
                    d->neverresult = d->type && ClassOf(d->type) != SC_FIXED &&
                                     find(named.begin(), named.end(), d) == named.end();
        function<void(Node *)> walk = [&](Node *n) {
            if (!n) return;
            if (auto d = Is<Defer>(n)) {
                CheckItem([&] {
                    vector<FnSpec *> ks;
                    collect(d->body, ks);
                    for (auto k : ks) {
                        if (!rfvia.count(k)) continue;
                        // The chain from the callee to the specialization
                        // with the site or the catch.
                        string chain;
                        for (auto s = k; rfvia[s] != s; s = rfvia[s])
                            Append(chain, " calls ", rfvia[s]->sf->qname, ", which");
                        Error(d, cat("defer body calls ", k->sf->qname, ", which", chain,
                                     " uses a long-distance return (a `return ... from` site, a "
                                     "frame one passes through, or a catch, §7.9): a defer body "
                                     "runs while such a return may be in flight (§6.6)"));
                    }
                    auto isnamed = [&](const VarDef *v) {
                        return find(named.begin(), named.end(), v) != named.end();
                    };
                    auto why = [&](const VarDef *v) {
                        return cat(v->name, ", which ", sp->sf->qname, " returns by name and so "
                                   "builds at its destination (§7.3): a defer runs after the value "
                                   "is complete (§6.6)");
                    };
                    // Such a local that v may lead to: where a reference or
                    // slice variable's binding, or a holder's contents, may
                    // point, and on through the holders those lie in. A
                    // binding only grows as the body is checked, so this is
                    // every place v may point when the defer runs.
                    auto reached = [&](const VarDef *v) -> const VarDef * {
                        vector<const VarDef *> work { v };
                        set<const VarDef *> seen { v };
                        while (!work.empty()) {
                            auto x = work.back();
                            work.pop_back();
                            for (auto c : x->components)
                                if (c && seen.insert(c).second) work.push_back(c);
                            // A root struct's field is never bound: its
                            // contents say where its own reference points.
                            auto bound = x->type && IsRefOrSlice(x->type) && !x->componentowner;
                            auto &r = bound ? (const Roots &)x->ref : x->contents;
                            for (auto &a : r.alts) {
                                if (!a.root) continue;
                                auto owner = a.root->componentowner ? a.root->componentowner
                                                                    : a.root;
                                if (isnamed(owner)) return owner;
                                if (seen.insert(a.root).second) work.push_back(a.root);
                            }
                        }
                        return nullptr;
                    };
                    auto check = [&](const VarDef *v, const string &how) {
                        if (isnamed(v)) Error(d, cat(how, why(v)));
                        if (auto n = reached(v))
                            Error(d, cat(how, v->name, ", which may lead to ", why(n)));
                    };
                    if (auto it = defermentions.find(d); it != defermentions.end())
                        for (auto v : it->second) check(v, "defer body names ");
                    for (auto k : ks)
                        for (auto &r : k->envreads)
                            check(r.var, cat("defer body calls ", k->sf->qname, ", which names "));
                });
            }
            RunChildren(n, walk);
        };
        walk(sp->body);
    }
}

// ------------------------------------------------------------------
// Statements.

// An expression in statement position: control constructs want no value;
// other values are computed and discarded. Like any statement, it is no
// part of a value being returned (CheckStmt).
inline void TypeCheck::CheckStmtExpr(Node *n) {
    DestScope ds(*this, Dest {});
    FlagScope rs(inreturn, false);
    NodeScope ns(*this, n);
    if (auto x = Is<IfExpr>(n)) { CheckIf(x, nullptr, false); n->exprtype = ast.voidtype; return; }
    if (auto x = Is<Block>(n)) {
        CheckBlockVal(x, nullptr, false);
        n->exprtype = ast.voidtype;
        return;
    }
    if (auto x = Is<MatchExpr>(n)) { CheckMatch(x, nullptr, false); n->exprtype = ast.voidtype; return; }
    if (auto x = Is<EarlyBlock>(n)) { CheckEarlyBlock(x, nullptr, false); n->exprtype = ast.voidtype; return; }
    if (auto x = Is<LoopExpr>(n)) { CheckLoop(x, nullptr, false); n->exprtype = ast.voidtype; return; }
    // A linear value the statement made and nothing took is dropped with it.
    auto fresh = cur.linearfresh.size();
    auto v = CheckValue(n, nullptr);
    if (v.type->kind == TY_FN)
        Error(n, cat("the function value ", ExprStr(n), " is named here but not called: write ",
                     ExprStr(n), "(...) to call it (§7.6)"));
    NoUntypedEmptyArray(v, n, "a statement");
    NoLinearDropped(fresh);
}

inline void TypeCheck::CheckVarDecl(VarDecl *vd, bool global) {
    TypeExpr *ann = nullptr;
    if (vd->type) {
        ConstNamesIn(vd->type);
        ann = DeclType(vd->type, Subst(vd->type));
        ValidateType(ann, vd->line, global ? VT_GLOBAL : VT_LOCAL);
        if (vd->isconst) ann = ast.ConstOf(ann);   // `const x: T` is `let x: const T`.
    }
    auto MakeDef = [&](size_t i) -> VarDef * {
        if (global) return vd->defs[i];  // Pre-created by the driver.
        if (vd->defs.size() <= i) vd->defs.push_back(nullptr);
        auto d = vd->defs[i] = ResetLocal(vd->defs[i]);
        d->name = vd->names[i];
        d->line = vd->line;
        d->isvar = vd->isvar;
        d->isreduce = vd->isreduce;
        d->reusable = vd->reusable;
        d->resulttemp = vd->results;
        d->depth = CurDepth();
        d->ownerspec = frames.back().spec;
        d->coroparam = vd->coroparam;
        EachParBody([&](ParBody &pb, size_t) { pb.locals.insert(d); });
        return d;
    };
    // The calls into a recursive cycle this frame has been inside before the
    // initializer about to be checked (CheckCycleInit).
    auto fi = (int)frames.size() - 1;
    auto calls = frames[fi].cyclecalls;
    auto Finish = [&](VarDef *d, TypeExpr *t, const Val *v, Node *init) {
        // An inferred reference or slice type is const where the value is
        // read-only (in this instantiation, say), as an annotation would
        // have to say for it to fit (§9.5).
        if (vd->isconst || (!ann && v && IsRefOrSlice(t) && !v->writable)) t = ast.ConstOf(t);
        if (t->kind == TY_VOID) Error(vd, "initializer has no value");
        if (t->kind == TY_FN)
            Error(vd, "function values are compile-time only and cannot be stored (§7.6)");
        // What a global may hold of linear values is the same whether its type
        // is written or inferred.
        if (global && !ann && HoldsLinear(t)) ValidateType(t, vd->line, VT_GLOBAL);
        d->type = t;
        if (d->isreduce && t->kind != TY_FLT)
            Error(vd, cat(d->name, " is declared reduce, which marks a float var that the iterations "
                          "of a par for or simd for may accumulate (§11.3); ",
                          IsIntT(t) ? "an integer var is a reduction as it is"
                                    : "a value of this type is never one"));
        TrackLinear(d);
        if (global) CheckVarExtent(d, vd);
        if (!global && ClassOf(t) != SC_FIXED) NoteEffect(E_STACK);
        if (v && IsRefOrSlice(t)) {
            BindRefProvenance(d, *v);
            if (t->cq) d->ref.writable = false;
            // An annotated one's binding FitsAt has noted.
            if (global && !ann && !v->isnull)
                NoteGlobalBinding(d, v->AsRoots(), v->byteview, PointeeOf(t), init->line);
        } else if (v && HoldsPlainRef(t) && !(ClassOf(t) == SC_ROOT && Is<StructLit>(init))) {
            NoteHolderBinding(d, *v, init);
        }
        if (vd->reusable) {
            auto kw = vd->reusable == RU_SLICES ? "reusable[]" : "reusable";
            if (!vd->isvar) FixError(vd, cat(kw, " requires var"), d->name, false);
            if (!IsArrayKind(t, A_GROW) || ClassOf(t->arr->sub) != SC_FIXED)
                Error(vd, cat(kw, " applies to grow-only arrays of fixed-size "
                                  "elements (§5.4)"));
            // `= []` leaves the element to what first goes into the pool
            // (§4.2), which CompletePending judges.
            if (IsPendingArray(t)) pendingpools[t] = d;
        }
        if (!global) {
            CheckCycleInit(d->type, cat("local ", d->name), fi, calls, d);
            vars.push_back(d);
            for (auto c : d->components) if (c) vars.push_back(c);
            GuardLinearArrays(vd, d);
        }
    };
    // A var global declared without an initializer starts as its type's
    // default value (§11.1), as if that were written as its initializer.
    if (global && vd->inits.empty() && ann) {
        string why;
        if (!HasDefault(ann, why))
            Error(vd, cat("global ", vd->names[0], " needs an initializer, since ",
                          TypeStr(ann), " has no default value: ", why));
        vd->inits.push_back(DefaultValue(ann, vd->line));
    }
    if (vd->inits.empty()) {
        if (!ann) Error(vd, "a declaration without an initializer needs a type");
        if (!UninitOK(ann))
            Error(vd, cat("a value of type ", TypeStr(ann),
                          " must be constructed at its declaration (§4.2)"));
        for (size_t i = 0; i < vd->names.size(); i++) {
            auto d = MakeDef(i);
            d->assigned = d->maybeassigned = false;
            Finish(d, ann, nullptr, nullptr);
            if (!FilledInPlace(ann)) continue;
            // Declared in a loop's body, it is filled anew by each iteration.
            erase_if(cur.fills, [&](const Fill &f) { return f.var == d; });
            fillused = true;
        }
        return;
    }
    if (vd->inits.size() == 1 && vd->names.size() > 1) {
        // let a, b = f();
        if (ann) Error(vd, "a type annotation is not supported on multi-value bindings");
        vector<VarDef *> defs;
        vector<Dest> dests;
        for (size_t i = 0; i < vd->names.size(); i++) {
            auto d = MakeDef(i);
            defs.push_back(d);
            dests.emplace_back(d);
        }
        {
            Saved<Node *> mn(multidestnode, vd->inits[0]);
            Saved<vector<Dest>> md(multidests, std::move(dests));
            CheckValue(vd->inits[0], nullptr);
        }
        auto call = Is<Call>(vd->inits[0]);
        if (!call || call->rettypes.size() != vd->names.size())
            Error(vd, cat((int64_t)vd->names.size(), vd->results ? " targets" : " names",
                          " need that many values", call ? cat(", and the call gives ",
                          (int64_t)call->rettypes.size()) : string()));
        auto rets = lastcallrets;
        for (size_t i = 0; i < vd->names.size(); i++) {
            auto d = defs[i];
            d->assigned = d->maybeassigned = true;
            // A reference result decays to a copy of a fixed-size pointee,
            // as a single binding's does, unless the declaration binds by
            // reference (`.=`); one to a non-fixed value binds it (§4.1).
            // A linear result is the handle it is, which the name now holds.
            auto linearref = rets[i].type->lq && IsPlainRef(rets[i].type);
            auto rv = vd->byref || linearref || IsNonFixedRef(rets[i]) ? rets[i]
                                                                      : DecayRef(rets[i]);
            // A decayed reference result is a copy of its pointee, while a
            // value result is built where it is received, from_bytes' array
            // included (NoRelRefCopy).
            if (IsPlainRef(rets[i].type) && !IsRefOrSlice(rv.type))
                NoRelRefCopy(vd->inits[0], rv.type, i, vd, &rv);
            CheckBindingRoot(d, rv, vd->inits[0]);
            Finish(d, rv.type, &rv, vd->inits[0]);
        }
        cur.linearfresh.erase(remove(cur.linearfresh.begin(), cur.linearfresh.end(), vd->inits[0]),
                              cur.linearfresh.end());
        return;
    }
    if (vd->inits.size() != vd->names.size())
        Error(vd, cat((int64_t)vd->names.size(), " name(s) with ",
                      (int64_t)vd->inits.size(), " initializer(s)"));
    for (size_t i = 0; i < vd->names.size(); i++) {
        auto d = MakeDef(i);
        Val v;
        calls = frames[fi].cyclecalls;
        {
            // The new variable's storage is the destination; a reference
            // or slice variable binds a value rather than storing one. An
            // annotated variable is a typed slot for constness (§9.5).
            DestScope ds(*this, Dest(d, ann && (ann->kind == TY_REF || ann->kind == TY_SLICE)));
            RootInitScope ris(*this, vd->inits[i], d);
            SlotScope ss(*this, ann != nullptr);
            auto refinit = Is<Unary>(vd->inits[i]);
            if (refinit && refinit->synth) {
                vd->inits[i] = refinit->child;
                refinit = nullptr;
            }
            if (vd->byref && !ann) {
                // `let r .= e;` binds a reference to e: an lvalue by
                // reference, a reference or slice value as it is (§3.8).
                v = CheckV(vd->inits[i], nullptr);
                if (v.isnull) Error(vd->inits[i], "null needs an annotated optional type");
                // A reference to a linear value borrows it.
                if (v.type->lq && IsRefOrSlice(v.type)) v.type = ast.BorrowedOf(v.type);
                if (v.lvalue && !IsRefOrSlice(v.type)) {
                    vd->inits[i] = AutoRef(vd->inits[i], v);
                } else if (!IsRefOrSlice(v.type)) {
                    Error(vd->inits[i], ".= binds a reference: the initializer must be a "
                                        "reference, a slice, or storage (a variable, field "
                                        "or element)");
                }
                vd->inits[i]->exprtype = v.type;
            } else if (!ann && refinit && refinit->op == T_BITAND) {
                // `let r = &x;` keeps the reference (an explicit &); every
                // other un-annotated initializer decays to the pointee.
                v = CheckV(vd->inits[i], nullptr);
                vd->inits[i]->exprtype = v.type;
                if (IsNonFixedRef(v))
                    Warn(vd->inits[i], cat("redundant &: ", ExprStr(refinit->child),
                                           " binds by reference without it (§4.1)"));
            } else {
                v = CheckValue(vd->inits[i], ann, false, false, !ann);
                // An un-annotated binding of a non-fixed lvalue is a
                // reference to it (§4.1), like an untyped parameter's, and
                // one of a reference to such a value is that reference,
                // which CheckValue keeps.
                if (!ann && IsNonFixedLValue(v)) vd->inits[i] = AutoRef(vd->inits[i], v);
                // A declaration without a type takes over a linear value
                // that nothing holds yet (§5.5),
                // and none that a variable holds (LinearVarNamed).
                if (!ann && v.type && !v.isnull && !v.emptyarr && (linearused || v.type->lq) &&
                    HoldsLinear(v.type)) {
                    if (auto src = LinearVarNamed(vd->inits[i]); src && !v.pointee) {
                        auto decl = cat(vd->isvar ? "var " : "let ", vd->names[i]);
                        auto isref = IsPlainRef(v.type);
                        auto copies = isref && !HoldsLinear(v.type->ref->sub);
                        Error(vd->inits[i],
                              cat(decl, " = ", src->name, " does not say what becomes of the "
                                  "linear value ", src->name, " holds: write ", decl, ": ",
                                  TypeStr(v.type), " = ", src->name, " to move it",
                                  copies ? ", " : " or ", decl, " .= ", src->name,
                                  " to borrow it",
                                  copies ? cat(", or copy(", src->name, ") for a copy of what "
                                               "it refers to")
                                         : string()));
                    }
                    ConsumeLinear(vd->inits[i], v.pointee);
                }
            }
        }
        if (IsUntypedEmptyArray(v.type) && !ann) {
            // `var out = [];` -- a grow-only array whose element type the
            // first push, append or assignment into it supplies (§4.2).
            if (!Is<ArrayLit>(vd->inits[i]))
                Error(vd->inits[i], cat("cannot infer the element type of []: only a var whose "
                                        "whole initializer is [] takes it from what goes into it "
                                        "first (§4.2); annotate the type of ", vd->names[i]));
            if (!vd->isvar)
                FixError(vd->inits[i], "a let bound to [] can never receive elements; "
                                       "annotate its type, or make it a var", vd->names[i], false);
            v.type = PendingArray(vd->inits[i]->line);
            vd->inits[i]->exprtype = v.type;
            v.emptyarr = false;
        }
        if (v.isnull && !ann)
            Error(vd->inits[i], "null needs an annotated optional type");
        if (!ann) {
            NoRelRefCopy(vd->inits[i], v.type, 0, vd, &v);
            CheckBindingRoot(d, v, vd->inits[i]);
        }
        d->assigned = d->maybeassigned = true;
        // A `let` is never assigned again, so its initializer's
        // non-negativity is the name's, unless a writable reference to it
        // (or to a `let` the initializer read) changes it (§4.4,
        // RelyOnNonneg). A `var` can be assigned anything later.
        d->nonneg = !vd->isvar && v.nonneg;
        d->nonnegfrom = d->nonneg ? v.nonnegfrom : nullptr;
        auto vt = LoadType(v.type);
        auto fltlit = vt && vt->kind == TY_FLT && !IsF32(vt) && LitFloat(v);
        d->constlit = !vd->isvar && !ann && !vd->byref &&
                      ((global && (v.ck == CK_INT || v.notconst)) || fltlit);
        d->constnot = d->constlit && v.notconst;
        d->constval = v.notconst ? ~v.litlo : v.ival;
        d->constuns = v.uns;
        d->constflt = v.ck == CK_FLT;
        d->constfval = v.fval;
        d->constknown = !vd->isvar && !vd->byref && (v.ck != CK_NONE || v.notconst);
        d->constsrc = v.constfrom;
        d->constfrom = d->constlit ? v.constfrom : nullptr;
        Finish(d, ann ? ann : v.type, &v, vd->inits[i]);
        if (auto y = Is<Yield>(vd->inits[i]); y && !vd->isvar && y->accepts.size() > 1)
            d->oneof = y->accepts;
        // A struct built here holds nothing in the linear fields its literal
        // left out, and an optional or a slice given a null or a [] nothing.
        if (d->linear && !d->type->lq) d->lin.empty = LitEmptyLeaves(vd->inits[i], d->type);
        if (d->linear && d->type->lq && LinearEmptyable(d->type) && HoldsNothing(vd->inits[i]))
            d->lin.state = LS_EMPTY;
        // A `let` reference bound to what a linear variable holds or points
        // at: a take() through it is one through that variable (LinearPath).
        if (linearused && !vd->isvar && !global && IsPlainRef(d->type) && !d->type->lq) {
            auto in = vd->inits[i];
            while (auto u = Is<Unary>(in)) in = u->child;
            if (auto id = Is<Ident>(in); id && id->vdef) {
                auto src = id->vdef;
                auto ht = src->narrowed ? src->narrowed : src->type;
                if (src->linearalias) d->linearalias = src->linearalias;
                else if (src->linear && ht &&
                         (IsPlainRef(ht) ? ht->lq : LinearPointee(ht) != nullptr))
                    d->linearalias = src;
            }
        }
        auto len = Is<Dot>(vd->inits[i]);
        if (!vd->isvar && !global && len && len->member == B_LEN &&
            d->type->kind == TY_INT && d->type->intstorage == IS_I64)
            d->markof = len->obj;
    }
}

// A binding without an annotation takes its value's own type, so no store
// rule (FitsAt) saw it; the variable must still not outlive what the value
// points into (§9.2) -- a temporary of the binding's own statement, say. A
// value pointing into a block whose value it is never gets here: the block
// rejected it as it closed (CheckBranchRoot).
inline void TypeCheck::CheckBindingRoot(VarDef *d, const Val &v, Node *at) {
    auto t = v.type;
    if (!t || v.isnull) return;
    auto isrs = IsRefOrSlice(t);
    if (!isrs && !HoldsPlainRef(t)) return;
    const Roots &roots = isrs ? v.AsRoots() : ContentsOf(v);
    // A global is storage, which no reference into a grow-shrink array is
    // stored in (§5.2), as FitsAt says of an annotated one.
    if (d->isglobal) {
        auto reach = false;
        if (auto gs = StoredIntoGrowShrink(v, roots, t, !isrs, &reach))
            Error(at, NeverStoredError(gs, MayPointWording(roots, gs), reach));
    }
    for (auto &a : roots.alts) {
        auto root = a.root;
        // The sentinel stands for a root not known yet, which a variable may hold.
        if (!root || root == temproot || Depth(root) <= Depth(d)) continue;
        auto what = !isrs ? "a value holding references" : t->kind == TY_SLICE ? "a slice"
                                                                                : "a reference";
        if (IsTemp(root))
            Error(at, cat("binding ", d->name, " to ", what, " rooted at a temporary, which "
                          "does not outlive it (§9.2): a temporary lasts until the end of its "
                          "statement, so bind it to a variable of its own first"));
        Error(at, cat("binding ", d->name, " to ", what, " rooted at ", root->name,
                      ", which does not outlive it (§9.2)"));
    }
}

// A non-fixed-size local is built where it is stored (§4.3), and a by-value
// argument in its parameter's slot (§7.2), so `var`, one of type t, has its
// data stack taken before its initializer runs: a call into the recursive
// cycle of frame fi there (JoinCycle counts them) keeps that stack across
// the call, as one in the local's scope does (§7.8), unless the stack is the
// function's result's (HoldLocal, for `local`).
inline void TypeCheck::CheckCycleInit(TypeExpr *t, const string &var, int fi, int calls,
                                      VarDef *local) {
    if (frames[fi].cyclecalls == calls || !NeedsCycleStack(t)) return;
    auto msg = cat(FrameFnName(fi), " calls into its recursive cycle while initializing "
                   "non-fixed-size ", var, ", which is built in place (§7.8)");
    if (local) HoldLocal(fi, local, msg);
    else Error(frames[fi].cyclecall, msg);
}

// §4.4: which lvalues accept `=` after construction.
inline void TypeCheck::AssignableClassCheck(TypeExpr *t, Node *at) {
    auto cls = ClassOf(t);
    if (cls == SC_ROOT) Error(at, "a root owner cannot be assigned as a whole; assign its fields instead");
    if (cls == SC_VARIABLE && !(t->kind == TY_ARRAY && t->arr->akind == A_LIMITED))
        Error(at, cat("a value of type ", TypeStr(t),
                      " is frozen at construction (§4.4); rebuild its container instead"));
}

// The right-hand side of a whole assignment, against the storage it
// replaces. Where that storage holds a resizable array (`arr`, rooted at
// `built`), the old elements are released first -- a shrink of the array,
// which anything still pointing into it rejects (§5.1, §5.2) -- and the new
// ones are built over them, so the assignment is a growth of it as well; the
// value then runs with that array under construction, which nothing it does
// may grow (§1.3(4)) or even use (§4.4): a reference to the whole array that
// it follows through a variable it takes one out of leads into the array
// being built (rebuilding, ExposedLater).
inline Val TypeCheck::CheckAssignedValue(Assign *a, TypeExpr *target, TypeExpr *arr,
                                         const Roots &built, Dest dest) {
    if (arr) {
        {
            FlagScope restore(rebuilding, true);
            ShrinkThrough(a, "assign", ExprStr(a->lval), built, target);
        }
        NoteGrow(a, built, cat("assign ", ExprStr(a->lval)), target);
    }
    SlotScope ss(*this, true);
    auto base = cur.growlog.size();
    auto v = CheckValueAt(a->rhs, target, dest);
    if (arr && !built.None()) {
        CheckGrowsSince(base, built, cat("the value assigned to ", ExprStr(a->lval)), target);
        CheckBuiltUses(a->rhs, a->lval, target, built, arr);
    }
    if (v.type->kind == TY_VOID && reachable)
        Error(a, "the right-hand side has no value");
    return v;
}

inline void TypeCheck::RecordLocation(Node *lval, const LVal &held, bool throughref, Line at) {
    // A shrink only frees element storage. A field path from a variable, or
    // from a reference to a resizable value, stays in that value's own
    // storage (a frame object's prefix included). A path through an element,
    // a slice or another reference stays live, and so does the pointee that
    // `=` writes through a path ending in a reference.
    auto owns = [&](TypeExpr *t) {
        return t && t->kind != TY_SLICE &&
               (t->kind != TY_REF || ClassOf(t->ref->sub) == SC_RESIZABLE);
    };
    auto infields = [&](Node *n) {
        while (auto d = Is<Dot>(n)) {
            n = d->obj;
            if (!Is<Ident>(n) && !owns(n->exprtype)) return false;
        }
        auto id = Is<Ident>(n);
        return id && id->vdef && owns(id->vdef->type);
    };
    // The location, evaluated before the right-hand side (HeldOperands): a
    // reference to the slot itself, not a read-back of what it holds.
    if (throughref || !infields(lval)) {
        Val loc;
        loc.type = ast.RefTo(held.type, at);
        loc.SetProv(held);
        nodevals[lval] = loc;
    } else {
        nodevals.erase(lval);
    }
}

inline void TypeCheck::CheckAssign(Assign *a) {
    // A result of `a, b = f();` stands for the call's value, which a target
    // takes as `a = f()` would take it: a non-fixed one is constructed there,
    // which from the result's variable is a copy of it (§7.1, §4.1).
    if (auto id = Is<Ident>(a->rhs)) {
        auto r = LookupVar(id->name, id->ns);
        if (r && r->resulttemp && r->type) {
            auto t = r->type;
            if (IsPlainRef(t) && ClassOf(t->ref->sub) != SC_FIXED)
                Error(a, cat("result ", id->name.substr(id->name.find('#') + 1), " of the call is a "
                             "reference to a value that is not fixed-size, which is not copied "
                             "implicitly (§4.1): bind it with `let`, and assign a copy(...) of it"));
            if (!IsRefOrSlice(t) && ClassOf(t) != SC_FIXED) {
                auto cp = ast.New<Call>(a->rhs->line, ast.New<Ident>(a->rhs->line, "copy"));
                cp->args.push_back(a->rhs);
                a->rhs = cp;
            }
        }
    }
    auto lv = CheckLValue(a->lval, a);
    ParCapturedWrite(a, a->lval, lv, a->op, a->rhs);
    // Generic code stores a whole value of a type parameter's type with `.=`
    // (§3.8): it rebinds where the type is a reference, and assigns as `=`
    // does where it is not, so moving elements never writes through them.
    if (a->op == T_DOTASSIGN && (lv.var ? lv.var->type : lv.type)->kind != TY_REF &&
        InGenericBody())
        a->op = T_ASSIGN;
    auto held = lv;
    auto throughref = a->op != T_DOTASSIGN && IsPlainRef(held.type);
    if (throughref) {
        DerefLValue(held, a->lval);
        // Out of a place the iteration owns, the reference leads to storage
        // it does not (§11.3).
        if (!lv.var) ParCapturedWrite(a, a->lval, held, a->op, a->rhs);
    }
    NoteWrite(throughref ? held : lv, lv.basevar);
    RecordLocation(a->lval, held, throughref, a->line);
    if (a->op == T_DOTASSIGN) { CheckRebind(a, lv); return; }
    if (lv.isvarint)
        Error(a, "varint fields are written only at construction (§3.6)");
    if (lv.type->kind == TY_REF && lv.type->ref->lenstorage == IS_VARINT)
        Error(a, "varint-width relative references are written only at construction");
    // References are transparent: `=` through a reference-typed location
    // (a narrowed optional included, since lv.type is the narrowed type)
    // writes the pointee; rebinding is `.=`.
    if (IsPlainRef(lv.type)) {
        if (a->op == T_ASSIGN) PointeeAssign(a, lv, held);
        else CompoundAssign(a, lv.type->ref->sub, PointeeWritable(lv, a));
        a->pointee = true;
        return;
    }
    if (IsOptional(lv.type))
        Error(a, "optional value must be narrowed before writing through it, "
                 "or rebound with .=");
    if (a->op != T_ASSIGN) {
        NoCopyWrite(a, lv);
        NoLetAssign(a, lv);
        CompoundAssign(a, lv.type, WholeWritable(lv));
        if (lv.var) RequireAssigned(lv.var, a);
        return;
    }
    // Plain value assignment.
    auto target = lv.var ? lv.var->type : lv.type;
    if (lv.var && !lv.var->assigned) {
        // First assignment of an uninitialized local constructs it.
    } else {
        NoCopyWrite(a, lv);
        NoLetAssign(a, lv);
        if (!WholeWritable(lv))
            Error(a, "cannot assign through this path (const, or a read-only "
                     "instantiation, §9.5)");
        AssignableClassCheck(target, a);
    }
    if (IsPendingArray(target)) {
        // `var x = []; x = other;` completes x from the assigned array.
        auto av = DecayRef(Probe(a->rhs));
        CompletePending(target, PendingElemFromSeq(av, a), a->line);
    }
    // An uninitialized local's first assignment constructs it; every other
    // assignment of a resizable array, or of a value holding one, replaces
    // elements that are already there.
    Roots built;
    auto arr = ResizableArrayIn(target);
    if (arr && (!lv.var || lv.var->assigned)) {
        if (lv.var) built.Set(lv.var, true); else built = lv;
        if (arr->arr->akind == A_GROW) GrowOnlyAssignKnown(a, built, arr == target);
    } else {
        arr = nullptr;
    }
    if (IsArrayKind(target, A_LIMITED) && (!lv.var || lv.var->assigned)) {
        Roots at = lv;
        if (lv.var) at.Set(lv.var, true);
        NoteGrow(a, at, cat("assign ", ExprStr(a->lval)), target);
    }
    auto killat = storeevents.size();
    auto v = CheckAssignedValue(a, target, arr, built,
                                Dest(lv, lv.var && IsRefOrSlice(target), lv.reached));
    ParCapturedAssign(a, lv);
    // The store writes over what the location holds once the value has
    // been computed, which may have taken a linear value out of it.
    auto linearstore = LinearAssign(a, lv, target);
    NoteKill(a->lval, lv, target, v, killat);
    if (lv.var) {
        NoLetReassign(a, lv.var, "assign to", "assigned");
        // Slice variables carry their value's provenance (refs use .=).
        if (target->kind == TY_SLICE) {
            if (!lv.var->refrootknown || lv.var->ref.Unknown()) BindRefProvenance(lv.var, v);
            else CheckRefRebindRoot(a, lv.var, v);
        }
        lv.var->assigned = lv.var->maybeassigned = true;
        KillNarrow(lv.var);
        if (IsIndexOpt(target)) {
            if (auto spec = CurRealFrame().spec; spec && lv.var->ownerspec != spec)
                spec->record.reboundoptionals.insert(lv.var);
            // As a rebind to a plain reference narrows an optional one.
            if (v.someindex) NarrowIndex(lv.var, a->line);
        }
        if (linearstore && lv.var->linear) {
            lv.var->lin = LinearFlow {};
            if (lv.var->type->lq && LinearEmptyable(lv.var->type) && HoldsNothing(a->rhs))
                lv.var->lin.state = LS_EMPTY;
        }
    } else if (lv.basevar && !lv.basevar->assigned) {
        NoteFillWrite(a->lval);
    }
}

// Whether the code being checked is a generic function's body, or a nested
// function's or function value's written inside one: a function with type
// parameters or untyped parameters (§7.7).
inline bool TypeCheck::InGenericBody() {
    for (auto sf = frames.back().sf; sf; sf = sf->outer)
        if (sf->IsGeneric()) return true;
    return false;
}

// `.=`: rebinds the reference stored at the location (§3.8).
inline void TypeCheck::CheckRebind(Assign *a, LVal &lv) {
    auto target = lv.var ? lv.var->type : lv.type;
    if (target->kind != TY_REF)
        Error(a, cat(".= rebinds references; the target has type ", TypeStr(target)));
    // A varint-width relative reference cannot be re-encoded in place
    // (its byte length could change, §3.6/§3.9).
    if (target->ref->lenstorage == IS_VARINT)
        Error(a, "varint-width relative references are written only at construction");
    if (lv.var) {
        if (!lv.var->isvar && lv.var->assigned)
            FixError(a, cat("cannot rebind let ", lv.var->name), lv.var->name, false);
    } else {
        NoLetAssign(a, lv);
        if (!lv.writable)
            Error(a, "cannot assign through this path (const, or a read-only "
                     "instantiation, §9.5)");
    }
    Val v;
    bool wasplain;
    auto killat = storeevents.size();
    {
        DestScope ds(*this, lv.var ? Dest(lv.var, true) : Dest(lv, false, lv.reached));
        // `r .= &x` is the documented spelling of a rebind (§3.8), so an
        // explicit & is not redundant here as it is at a binding destination.
        SlotScope ss(*this, true);
        v = CheckV(a->rhs, target);
        if (BindsRef(v, target)) a->rhs = AutoRef(a->rhs, v, !target->cq);
        wasplain = IsPlainRef(v.type);
        auto moved = v.type && !v.isnull && (linearused || v.type->lq) && HoldsLinear(v.type);
        MustFit(v, a->rhs, target);
        if (moved && HoldsLinear(target)) ConsumeLinear(a->rhs);
    }
    // As an assignment's: after the value, which may have emptied the slot.
    auto linearstore = LinearAssign(a, lv, target);
    a->rhs->exprtype = v.type;
    if (lv.var) {
        NoLetReassign(a, lv.var, "rebind", "bound");
        if (!lv.var->refrootknown || lv.var->ref.Unknown()) BindRefProvenance(lv.var, v);
        else if (!v.isnull) CheckRefRebindRoot(a, lv.var, v);
        lv.var->assigned = lv.var->maybeassigned = true;
        if (linearstore && lv.var->linear) {
            lv.var->lin = LinearFlow {};
            if (LinearEmptyable(lv.var->type) && HoldsNothing(a->rhs)) lv.var->lin.state = LS_EMPTY;
        }
        // What it saw emptied was of the struct it pointed at before.
        if (lv.var->linearborrow) lv.var->lin.empty = 0;
        // Rebinding an optional settles its nullness — narrowed only when
        // the new value is provably non-null (a plain reference).
        if (target->ref->optional) {
            auto spec = CurRealFrame().spec;
            if (spec && lv.var->ownerspec != spec)
                spec->record.reboundoptionals.insert(lv.var);
            if (!v.isnull && wasplain) {
                SetNarrowed(lv.var, NarrowedRef(target, a->line));
            } else {
                KillNarrow(lv.var);
            }
        }
    } else {
        // The slot a field path names, rebound to null, holds nothing; a
        // variable rebound holds its binding, which is its provenance.
        NoteKill(a->lval, lv, target, v, killat);
    }
}

// Provenance for writing the pointee of the reference at lv.
inline bool TypeCheck::PointeeWritable(LVal &lv, Node *at) {
    // The pointee is the parent's storage (§11.3).
    if (lv.parcapt || lv.parloaded) return false;
    if (lv.var) {
        RequireAssigned(lv.var, at);
        return lv.var->ref.writable;
    }
    // Read out of a slot: writable unless the slot's type says const, the
    // only way a read-only reference got into it (§9.5).
    return !lv.type->cq;
}

// `r = v` through the reference at lv, whose pointee is the location `at`
// (DerefLValue): where the reference points is the destination, which for a
// reference to a slice is the slot it names (StoreIntoSlot).
inline void TypeCheck::PointeeAssign(Assign *a, LVal &lv, const LVal &at) {
    auto pt = lv.type->ref->sub;
    if (!PointeeWritable(lv, a))
        Error(a, "cannot write through this reference: non-writable provenance (§9.5)");
    if (pt->kind == TY_INT && pt->intstorage == IS_VARINT)
        Error(a, "varint fields are written only at construction (§3.6)");
    AssignableClassCheck(pt, a);
    auto arr = ResizableArrayIn(pt);
    Roots built;
    if (arr) built = at;
    if (arr && arr->arr->akind == A_GROW) GrowOnlyAssignKnown(a, built, arr == pt);
    Dest dest(at, false, at.reached);
    dest.slot = pt->kind == TY_SLICE;
    if (IsArrayKind(pt, A_LIMITED)) NoteGrow(a, at, cat("assign ", ExprStr(a->lval)), pt);
    auto killat = storeevents.size();
    auto v = CheckAssignedValue(a, pt, arr, built, dest);
    LinearAssign(a, at, pt);
    // Through a reference variable the part written is its whole pointee; a
    // reference loaded out of a field names no part KillPath can.
    if (Is<Ident>(a->lval)) NoteKill(a->lval, at, pt, v, killat);
}

// A slice v stored into the slot a reference to a slice names, which lies in
// storage r owns, or where `bound` in storage r's references lead to (§3.8).
// A slice variable's own slot is assigned as `s = v` would assign it
// (RebindSliceVar), whether it is the one place the store went or one it may
// have. A parameter's class stands for a slot of the caller's, whose
// variable the call re-binds (ApplyCalleeStores), but it may also be a
// variable of a function the body is nested in, which the body names itself:
// each such one a reference has been made to (VarDef::slotref) is re-bound
// here, but for what was loaded through the class, which the slot held
// already. A body naming one is checked again for a call after a reference
// to it is made (EnvIs). A global's binding matters only to the judgement of
// the globals, which the calls' re-bindings reach. Returns whether a binding
// changed.
inline bool TypeCheck::StoreIntoSlot(Node *at, VarDef *r, bool bound, TypeExpr *slice,
                                     const Val &v, const string &via) {
    if (bound) return false;
    if (auto sv = SliceVarOf(r)) return RebindSliceVar(at, sv, v, via);
    if (!IsClassRoot(r)) return false;
    Val nv = v;
    erase_if(nv.alts, [&](const RootAlt &a) { return !a.exact && a.from == r; });
    if (nv.None()) return false;
    auto changed = false;
    VisibleVars([&](VarDef *x) {
        auto sv = SliceVarOf(x);
        if (sv && sv->slotref && !sv->isglobal && Depth(sv) <= Depth(r) &&
            TypeEq(sv->type, slice))
            changed = RebindSliceVar(at, sv, nv, " through a reference that may name it") ||
                      changed;
    });
    return changed;
}

// Slice variable sv, assigned v through a reference (StoreIntoSlot): checked
// and bound as its own assignment would be (CheckAssign). One that points
// nowhere yet, in a loop's discovery pass or a cycle's first round, is left
// to the pass or round that binds it. A body nested in sv's function names
// sv this way as surely as by its name (NoteEnvRead).
inline bool TypeCheck::RebindSliceVar(Node *at, VarDef *sv, const Val &v, const string &via) {
    if (!sv->refrootknown || sv->ref.Unknown()) return false;
    NoteEnvRead(sv);
    return CheckRefRebindRoot(at, sv, v, via);
}

// A reference variable keeps one root for its whole life (see header
// note): re-assignments must carry the same root, or one at the same
// scope depth (which is equivalent for the outlives check). Returns whether
// the binding changed.
inline bool TypeCheck::CheckRefRebindRoot(Node *at, VarDef *vd, const Val &rv,
                                          const string &via) {
    auto changed = false;
    if (rv.byteview && !vd->ref.byteview) {
        vd->ref.byteview = true;
        NoteFact(vd);
        changed = true;
    }
    if (rv.freshview && !vd->ref.freshview) {
        vd->ref.freshview = true;
        NoteFact(vd);
        changed = true;
    }
    auto rootname = [](VarDef *r) { return r ? r->name : string_view("static data"); };
    // The variable may point wherever it did and wherever the new value may:
    // a later read sees either. A root it did not have joins only at the
    // depth of its binding.
    auto added = rv.Any([&](const RootAlt &a) { return !vd->ref.Has(a.root); });
    auto nr = rv.Root();
    if (added && Depth(nr) != Depth(vd->ref.Root())) {
        if (!via.empty())
            Error(at, cat("storing a slice rooted at ", rootname(nr), " into ", vd->name, via,
                          ": ", vd->name, " is bound to one rooted at ",
                          rootname(vd->ref.Root()), ", at a different scope depth (§9.2)"));
        // A parameter's class names the variable its call was given, which
        // is where the scope depth comes from.
        auto describe = [&](VarDef *r) -> string {
            if (!r) return "static data";
            if (IsTemp(r)) return "a temporary";
            if (!IsClassRoot(r)) return string(r->name);
            auto from = UltimateRoot(r);
            return cat("the caller's storage behind ", r->name,
                       from && from->type && !from->isglobal ? cat(" (", from->name, ")") : "");
        };
        Error(at, cat("re-binding ", vd->name, " with a reference rooted at a different "
                      "scope depth is not supported; declare a new variable (§9.2): ",
                      vd->name, " is bound to one rooted at ", describe(vd->ref.Root()),
                      ", and this one is rooted at ", describe(nr)));
    }
    // Nor does a variable that points into no grow-shrink array start to:
    // what read it before -- earlier in a loop, through a reference to it --
    // may have stored it (§5.2).
    auto was = GrowShrinkTaint(vd->ref, vd->type);
    if (!was) {
        auto reach = false;
        if (auto gs = GrowShrinkTaint(rv, vd->type, &reach))
            Error(at, cat("re-binding ", vd->name, " to a reference that may point into a "
                          "grow-shrink array (", reach ? ReachedThroughStr(gs) : string(gs->name),
                          "), where it pointed into none, is not supported; declare a new "
                          "variable (§5.2)"));
    }
    // A pool reference is one for its whole life, carrying the freelist of
    // the pool it points at (codegen's gs_pref): a rebind gives it a pool of
    // each kind it has (§5.4).
    if (vd->ref.reusable & ~rv.reusable) {
        if (vd->ref.reusable == (RU_SLOTS | RU_SLICES)) {
            // Both kinds are what a standalone check assumes for a parameter
            // no call has given a pool (CheckUnreached): the rebind settles it.
            vd->ref.reusable &= rv.reusable;
            NoteFact(vd);
            changed = true;
        } else {
            auto kind = [](int ru) { return ru == RU_SLICES ? "reusable[]" : "reusable"; };
            Error(at, cat("re-binding ", vd->name, " to a reference ",
                          rv.reusable ? cat("to a ", kind(rv.reusable), " pool")
                                      : string("that is not a pool reference"),
                          ", where it was bound to a ", kind(vd->ref.reusable),
                          " pool, is not supported; declare a new variable (§5.4)"));
        }
    }
    // A rebind to other storage keeps the lifetime bound but means the
    // variable no longer names one array: a read inside a loop this rebind
    // is in sees both on the next pass (CheckLoopPasses).
    return AddBinding(vd, rv) || changed;
}

// A `let` binding or field is not assigned as a whole (§4.4).
inline void TypeCheck::NoLetAssign(Node *at, const LVal &lv) {
    if (lv.letbound && !lv.copyof)
        FixError(at, cat("cannot assign to let ", lv.letname, " (§4.4)"), lv.letname, false);
}

// A `let` declared without a value gets one once: where it does, no path
// may have given it one before, the value just checked included (§4.4).
inline void TypeCheck::NoLetReassign(Node *at, const VarDef *vd, const char *verb,
                                     const char *done) {
    if (!vd->isvar && vd->maybeassigned)
        FixError(at, cat("cannot ", verb, " let ", vd->name, ", which may be ", done,
                         " already (§4.4)"), vd->name, false);
}

// A by-value `for` or `match` binding is a copy of the element: a write
// would update the copy and nothing else (§6.5, §8.1).
inline void TypeCheck::NoCopyWrite(Node *at, const LVal &lv) {
    if (lv.copyof)
        CopyError(at, cat("cannot write ", lv.copyof->name, ": a by-value binding is a copy "
                          "of the element; bind it by reference (&", lv.copyof->name,
                          ") to write the element (§6.5)"), lv.copyof);
}

// Whether `=`, a compound assignment or `++`/`--` may write the location as
// a whole. A variable is assigned as its binding allows (NoLetAssign,
// NoCopyWrite): the `const` of its type is about its contents, so a
// `var s: const u8[:]` moves on with `s = s[1..]` while its bytes stay
// read-only (§9.5). A field or element is as writable as the path to it.
inline bool TypeCheck::WholeWritable(const LVal &lv) {
    return lv.var || lv.writable;
}

inline void TypeCheck::CompoundAssign(Assign *a, TypeExpr *st, bool writable) {
    if (!writable)
        Error(a, "cannot assign through this path (const, or a read-only "
                 "instantiation, §9.5)");
    auto isbit = a->op == T_ANDEQ || a->op == T_OREQ || a->op == T_XOREQ;
    auto isshift = a->op == T_SHLEQ || a->op == T_SHREQ;
    if (IsIndexT(st)) NoIndexUpdate(a, TName(a->op), st);
    if (IsOpaque(LoadType(st))) {
        // An exemplar's opaque value (CheckExemplars) takes any operand.
        Operand(a->rhs);
    } else if (st->kind == TY_INT && st->intstorage != IS_VARINT && isshift) {
        // A shift count is any integer type, masked to the width (§6.2).
        CheckIntAny(a->rhs);
    } else if (st->kind == TY_INT && st->intstorage != IS_VARINT) {
        // The update computes at the target's type; the operand must
        // reach it implicitly (literal fit or widening, §6.3).
        CheckValue(a->rhs, st);
    } else if (st->kind == TY_FLT && !isbit && !isshift) {
        CheckValue(a->rhs, st);
    } else if (!isbit && !isshift && ElementwiseOK(st)) {
        // Aggregate operands keep exactly the destination's type; a scalar
        // may scale its leaves. Slices and differently typed arrays cannot
        // adapt here merely because plain assignment could copy them.
        auto rv = Operand(a->rhs);
        NoUntypedEmptyArray(rv, a->rhs, TName(a->op));
        auto rt = LoadType(rv.type);
        if ((a->op == T_MULEQ || a->op == T_DIVEQ) &&
            (IsIntT(rt) || rt->kind == TY_FLT)) {
            if (auto scalar = ElementwiseScalarType(st)) {
                auto fitted = rv;
                MustFit(fitted, a->rhs, scalar);
                RetypeOperand(a->rhs, rv, scalar);
                return;
            }
        }
        if (!TypeEq(LoadType(st), rt))
            Error(a, cat("operator ", TName(a->op), " cannot be applied to ",
                         TypeStr(st), " and ", TypeStr(rt)));
    } else if (st->kind == TY_INT) {
        Error(a, "varint fields are written only at construction (§3.6)");
    } else {
        Error(a, cat("operator ", TName(a->op), " cannot be applied to ", TypeStr(st)));
    }
}

inline void TypeCheck::CheckIncDec(IncDec *x) {
    auto lv = CheckLValue(x->lval);
    auto st = lv.type;
    ParCapturedWrite(x, x->lval, lv, x->op, nullptr);
    if (IsPlainRef(lv.type) && lv.var) {
        NoteWrite(RefProvOf(lv.var), lv.basevar);
    } else if (IsPlainRef(lv.type)) {
        // Through a reference stored in the place: a write of where it
        // points, as an assignment's is (CheckAssign).
        auto held = lv;
        DerefLValue(held, x->lval);
        ParCapturedWrite(x, x->lval, held, x->op, nullptr);
        NoteWrite(held, lv.basevar);
    } else {
        NoteWrite(lv, lv.basevar);
    }
    auto writable = WholeWritable(lv);
    if (IsPlainRef(lv.type)) {
        st = lv.type->ref->sub;
        writable = PointeeWritable(lv, x);
    } else {
        NoCopyWrite(x, lv);
        NoLetAssign(x, lv);
        if (lv.var) RequireAssigned(lv.var, x);
    }
    if (!writable) Error(x, "cannot modify through this path (const, or a read-only "
                            "instantiation, §9.5)");
    if (!IsIntT(st))
        Error(x, cat(TName(x->op), " requires an integer lvalue, got ", TypeStr(st)));
    if (st->ix) NoIndexUpdate(x, TName(x->op), st);
}

// An update computes a plain integer, which an index or bound type does not
// take back (§3.11).
inline void TypeCheck::NoIndexUpdate(Node *at, const char *op, TypeExpr *st) {
    Error(at, cat(op, " cannot update a ", TypeStr(st), ": what it computes is a plain ",
                  IntStorageName(st->intstorage), "; compute it, then convert it back with `as ",
                  TypeStr(st), "` (§3.11)"));
}

// ------------------------------------------------------------------
// par for and simd for bodies (§11.3; the state is TypeCheck::ParBody).

inline TypeCheck::ParBody *TypeCheck::CurParBody() {
    if (parbodies.empty()) return nullptr;
    auto &pb = parbodies.back();
    return pb.frame == RealFrameIndex() ? &pb : nullptr;
}

// Whether vd is the enclosing function's or the program's, as the body
// sees it: anything in scope that the body did not declare.
inline bool TypeCheck::ParCaptured(VarDef *vd) {
    auto pb = CurParBody();
    return pb && ParCapturedIn(*pb, vd);
}

inline bool TypeCheck::ParCapturedIn(ParBody &pb, VarDef *vd) {
    if (!vd) return false;
    while (vd->componentowner) vd = vd->componentowner;
    if (vd->isglobal) return true;
    if (pb.locals.count(vd)) return false;
    for (auto i = (int)vars.size() - 1; i >= 0; i--)
        if (vars[i] == vd) return i < pb.varbase;
    return true;
}

// A mention of a captured variable: read-only from here, as the innermost
// loop sees it, and a free use in every loop around that captures it too,
// until one of them turns out to own what the mention reaches (ParOwnedUse).
inline void TypeCheck::ParCapture(VarDef *vd, Val &v, Node *at) {
    if (!ParCaptured(vd)) return;
    v.parcapt = vd;
    v.parwritable = v.writable;
    v.writable = false;
    v.paruse = at;
    v.parown = vd->type && vd->type->kind != TY_REF;
    if (v.hasslot) v.slot.writable = false;
    EachParBody([&](ParBody &pb, size_t) {
        if (ParCapturedIn(pb, vd)) pb.freeuses[vd].push_back(at);
    });
}

inline void TypeCheck::ParCaptureLV(VarDef *vd, LVal &lv, Node *at) {
    if (!ParCaptured(vd)) return;
    lv.parcapt = vd;
    lv.parwritable = lv.writable;
    lv.writable = false;
    lv.paruse = at;
    EachParBody([&](ParBody &pb, size_t) {
        if (ParCapturedIn(pb, vd)) pb.freeuses[vd].push_back(at);
    });
}

// A step through a reference or into a slice takes the path's writability
// from the binding again (DerefLValue, SliceProvenance); inside a par body
// the pointee and the elements are the parent's storage still. Where the
// step was one (`crossed`), what the iteration may come to own is as
// writable as the pointee or the elements are, whatever the variable that
// holds the reference or slice was: a read-only argument's stay read-only.
inline void TypeCheck::ReapplyParCapture(LVal &lv, bool crossed) {
    if (!lv.parcapt) return;
    if (crossed) lv.parwritable = lv.writable;
    lv.writable = false;
}

// The iteration's index: the binder of a range or count, or the index
// binder of a sequence loop, whose element binder is a value two
// iterations may share.
inline bool TypeCheck::IsParIndex(Node *idx) {
    auto pb = CurParBody();
    return pb && IsParIndexOf(*pb, idx);
}

inline bool TypeCheck::IsParIndexOf(ParBody &pb, Node *idx) {
    auto id = Is<Ident>(idx);
    if (!id || !id->vdef) return false;
    auto l = pb.loop;
    auto seq = l->iterkind == IK_ARRAY || l->iterkind == IK_SLICE;
    return id->vdef == (seq ? l->idxdef : l->vdef);
}

// The marked loop whose index `idx` is, among those around here that
// capture vd: an iteration of it owns vd's element or chunk at that index.
// `k` is its place in parbodies; the innermost is the last.
inline TypeCheck::ParBody *TypeCheck::ParIndexOwner(VarDef *vd, Node *idx, size_t &k) {
    auto frame = RealFrameIndex();
    for (k = parbodies.size(); k-- > 0 && parbodies[k].frame == frame;) {
        if (!ParCapturedIn(parbodies[k], vd)) break;
        if (IsParIndexOf(parbodies[k], idx)) return &parbodies[k];
    }
    return nullptr;
}

// A mention of a captured variable that no other iteration's writes can
// reach: the one its path's base made is not a free use after all.
inline void TypeCheck::ParOwnedUse(VarDef *vd, Node *at) {
    if (auto pb = CurParBody()) ParOwnedUseIn(*pb, vd, at);
}

inline void TypeCheck::ParOwnedUseIn(ParBody &pb, VarDef *vd, Node *at) {
    while (auto d = Is<Dot>(at)) at = d->obj;
    auto it = pb.freeuses.find(vd);
    if (it == pb.freeuses.end()) return;
    auto &uses = it->second;
    for (size_t i = uses.size(); i-- > 0;)
        if (uses[i] == at) {
            uses.erase(uses.begin() + i);
            break;
        }
}

// An element or chunk the iteration owns, of the array `path` names
// (ParBody::Owned); `shape` is a chunk's partition as written.
inline TypeCheck::ParBody::Owned *TypeCheck::ParOwned(ParBody &pb, VarDef *var, Node *path,
                                                      const Roots &roots, bool view, Node *at,
                                                      const string &shape) {
    ParBody::Owned o;
    o.var = var;
    o.path = ExprStr(path);
    o.roots = roots;
    o.view = view;
    o.chunk = !shape.empty();
    o.shape = shape;
    o.at = at;
    pb.owned.push_back(o);
    return &pb.owned.back();
}

// The partition a chunk at the iteration's index is owned within is the
// loop's, the same in every iteration: an expression of the binders or
// of the body's own variables is refused, and so is a call of a function
// that names one, a nested function's or a block's free variable
// (FnSpec::outerreads, final once the body is checked).
inline void TypeCheck::ParInvariant(ParBody &pb, Node *e, const char *what) {
    auto refuse = [&](Node *n, const string &why) {
        Error(n, cat(what, " must be the same in every iteration of a ", ParName(pb.loop),
                     ", whose chunks are disjoint only within one partition (§11.3): ", why));
    };
    function<void(Node *)> walk = [&](Node *n) {
        if (!n) return;
        if (auto id = Is<Ident>(n); id && id->vdef && pb.locals.count(id->vdef))
            refuse(n, cat(id->name, " is the iteration's own"));
        if (auto c = Is<Call>(n)) {
            auto callee = [&](FnSpec *k) {
                if (!k) return;
                for (auto v : k->outerreads)
                    if (pb.locals.count(v))
                        refuse(n, cat(k->sf->name, " reads ", v->name, ", the iteration's own"));
            };
            callee(c->spec);
            for (auto d : c->dispatch) callee(d);
        }
        n->Children(walk);
    };
    walk(e);
}

// A reference or slice loaded out of storage inside a par for body points
// where that storage said, which is the enclosing function's or the
// program's unless every root is the iteration's own: no iteration owns
// it, so a write through it is refused (ParCapturedWrite), and a read is
// a free use of its roots (CheckParBody).
inline void TypeCheck::ParLoaded(Prov &p, Node *at) {
    auto pb = CurParBody();
    if (!pb) return;
    auto loaded = false;
    for (auto &a : ParAlts(p)) {
        auto root = a.root;
        if (IsTemp(root) || !ParCaptured(root)) continue;
        EachParBody([&](ParBody &b, size_t) {
            if (!ParCapturedIn(b, root)) return;
            b.loadeduses[root].push_back(at ? at : pb->loop);
            if (!a.exact) b.bounded.insert(root);
        });
        loaded = true;
    }
    if (!loaded) return;
    p.parloaded = true;
    p.writable = false;
}

// A length or capacity of an array of type t, which nothing the body may do
// changes: of a fixed array; of a variable-size one, which no iteration
// owns or declares; and of anything in a captured variable's own storage,
// which is read-only. Through a reference the array may be one an
// iteration grows within its own element (a `T[..k]`), or a slice in a
// slot it assigns: that length is read like any other value there.
inline void TypeCheck::ParLengthRead(const Val &recv, Node *at, TypeExpr *t) {
    auto constant = t->kind == TY_ARRAY && (t->arr->akind == A_FIXED || ClassOf(t) != SC_FIXED);
    if (!constant && !recv.parown) return;
    // The receiver is a captured variable, or a field of one.
    auto id = Is<Ident>(recv.paruse);
    auto vd = recv.parcapt ? recv.parcapt : id ? id->vdef : nullptr;
    EachParBody([&](ParBody &pb, size_t) {
        if (vd) ParOwnedUseIn(pb, vd, recv.paruse ? recv.paruse : at);
        if (!recv.parloaded) return;
        for (auto &a : recv.alts) {
            auto it = pb.loadeduses.find(a.root);
            if (it == pb.loadeduses.end()) continue;
            auto &uses = it->second;
            for (size_t i = uses.size(); i-- > 0;)
                if (uses[i] == at) {
                    uses.erase(uses.begin() + i);
                    break;
                }
        }
    });
}

// A captured variable of a type a reduction may have: a local var of the
// enclosing function that is an integer (an index is not) or a float.
inline bool TypeCheck::ReducibleVar(const VarDef *vd) {
    return !vd->isglobal && vd->isvar &&
           ((IsIntT(vd->type) && !vd->type->ix) || vd->type->kind == TY_FLT);
}

// A write whose path starts at a captured variable: the variable itself,
// which a reducible var may take as a reduction, or a path into it that
// nothing made the iteration's own. A `=` from a call is judged once the
// call is resolved (ParCapturedAssign): it may be `x = min(x, e)`.
inline void TypeCheck::ParCapturedWrite(Node *at, Node *target, LVal &lv, TType op, Node *rhs) {
    auto pb = CurParBody();
    if (!pb) return;
    if (!lv.parcapt) {
        if (!lv.parloaded || lv.writable) return;
        // One of the places it may lead, the program's own before std's.
        VarDef *into = nullptr;
        auto later = false;
        for (auto &a : ParAlts(lv)) {
            if (a.root == anyglobal) later = true;
            else if (!IsTemp(a.root) && ParCaptured(a.root) && (!into || NamedBefore(a.root, into)))
                into = a.root;
        }
        Error(at, cat("this path writes through a reference or slice loaded out of storage, into ",
                      into ? ClassParamName(into)
                      : later ? "a global declared after this function is first called"
                              : "the enclosing function's storage",
                      ", which no iteration of this ", ParName(pb->loop), " owns: owning an "
                      "element or chunk does not extend to what the references and slices "
                      "stored in it point at (§11.3)"));
    }
    auto vd = lv.parcapt;
    if (lv.var == vd) {
        auto reducible = ReducibleVar(vd);
        if (op == T_ASSIGN && reducible && Is<Call>(rhs)) return;
        // An integer var is a reduction under any of the operators, exact in
        // any order; a float var only as a `reduce var`, under the three its
        // blocks and lanes fold (§11.3).
        auto arith = op == T_PLUSEQ || op == T_MINUSEQ || op == T_MULEQ;
        auto intop = arith || op == T_ANDEQ || op == T_OREQ || op == T_XOREQ || op == T_INC ||
                     op == T_DEC;
        auto isflt = vd->type->kind == TY_FLT;
        if (reducible && (isflt ? vd->isreduce && arith : intop)) {
            NoteReduction(vd, ReduceOpOf(op), at, target);
            return;
        }
        ParAssignRefused(at, vd, reducible && isflt && arith);
    }
    auto owner = vd->isglobal ? "program" : "function";
    if (!lv.writable)
        Error(at, cat("this path writes into ", vd->name, ", which the enclosing ", owner,
                      " owns: the body of a ", ParName(pb->loop), " writes a captured array "
                      "only through its `for &x` element, at the iteration's index, or "
                      "through a chunk at it (§11.3)"));
}

// A `=` to a captured var from a call, once the call is resolved: `x =
// min(x, e)` or `x = max(x, e)` with std's two-argument min or max, the
// variable first, is a reduction (§11.3), each compare then keeping x on a
// tie and skipping a NaN e as the sequential loop's does. Any other call is
// refused as ParCapturedWrite refuses an assignment.
inline void TypeCheck::ParCapturedAssign(Assign *a, LVal &lv) {
    auto pb = CurParBody();
    if (!pb || !lv.parcapt || lv.var != lv.parcapt || a->op != T_ASSIGN) return;
    auto vd = lv.parcapt;
    if (!ReducibleVar(vd)) return;
    auto c = Is<Call>(a->rhs);
    auto sf = c && c->spec ? c->spec->sf : nullptr;
    auto minmax = sf && (sf->name == "min" || sf->name == "max") && sf->params.size() == 2 &&
                  ast.StdlibFile(sf->line.fileidx);
    auto args = c ? c->ValueArgNodes() : vector<Node *> {};
    auto isvar = [&](size_t i) {
        auto id = args.size() == 2 ? Is<Ident>(args[i]) : nullptr;
        return id && id->vdef == vd;
    };
    if (minmax && isvar(0)) {
        if (vd->type->kind == TY_FLT && !vd->isreduce) ParAssignRefused(a, vd, true);
        NoteReduction(vd, sf->name == "min" ? RO_MIN : RO_MAX, a, a->lval, args[0]);
        return;
    }
    if (minmax && isvar(1))
        Error(a, cat("write ", vd->name, " = ", sf->name, "(", vd->name, ", ...), the variable "
                     "first, for the iterations of a ", ParName(pb->loop), " to accumulate ",
                     vd->name, " as a reduction (§11.3): a tie and a NaN then resolve as in the "
                     "sequential loop"));
    ParAssignRefused(a, vd, false);
}

// A captured var the body accumulates (§11.3): its operation, one throughout
// the body, and the mentions of it that the write is (`also`: the variable
// as a min's or max's argument). It is a reduction of every marked loop
// around the write that captures it, an inner loop's total being one term
// of the outer loop's.
inline void TypeCheck::NoteReduction(VarDef *vd, ReduceOp op, Node *at, Node *target, Node *also) {
    EachParBody([&](ParBody &pb, size_t) {
        if (!ParCapturedIn(pb, vd)) return;
        if (auto prev = pb.Reduction(vd)) {
            if (*prev != op)
                Error(at, cat(vd->name, " is accumulated with ", ReduceOpName(*prev),
                              " elsewhere in this ", ParName(pb.loop),
                              " body: a reduction uses one operator throughout (§11.3)"));
        } else {
            pb.reductions.push_back({ vd, op });
        }
        pb.reductionwrites.insert(target);
        if (also) pb.reductionwrites.insert(also);
    });
}

// A whole write to a captured var that is not a reduction. One that would be
// a reduction of a float declared `reduce var` (floatshape) is told so.
inline void TypeCheck::ParAssignRefused(Node *at, VarDef *vd, bool floatshape) {
    auto pb = CurParBody();
    if (floatshape && !vd->isreduce)
        Error(at, cat(vd->name, " is a float variable of the enclosing function, which the "
                      "iterations of a ", ParName(pb->loop), " may accumulate only if it is "
                      "declared `reduce var` (§11.3), its terms then being combined in a fixed "
                      "order of blocks and lanes rather than the loop's; or write a "
                      "per-iteration element instead"));
    auto owner = vd->isglobal ? "program" : "function";
    Error(at, cat(vd->name, " is a variable of the enclosing ", owner, ": the iterations of a ",
                  ParName(pb->loop), " may not assign it (§11.3); a reduction accumulates an "
                  "integer var with one of += -= *= &= |= ^= ++ --, a `reduce var` float with "
                  "one of += -= *=, and either as ", vd->name, " = min(", vd->name, ", e) or ",
                  vd->name, " = max(", vd->name, ", e); or write a per-iteration element instead"));
}

// A write of the places rooted at r, by a path starting at basevar where
// it did: the par body's written roots, and the specialization's writes
// outside its own activation, through which a par body judges a call.
inline void TypeCheck::NoteWrite(const Roots &r, VarDef *basevar) {
    auto sp = CurRealFrame().spec;
    auto owner = [](VarDef *v) {
        while (v->componentowner) v = v->componentowner;
        return v;
    };
    auto outer = [&](VarDef *v, bool exact) {
        if (!sp || !v) return;
        if (OutsideActivation(v)) {
            sp->outerwrites.insert(v);
            if (!exact) sp->outerbounds.insert(v);
        } else if (auto o = owner(v); IsClassRoot(o) && ClassSpecOf(o) == sp) {
            sp->classwrites.insert(v);
            if (!exact) sp->classloadwrites.insert(v);
        }
    };
    for (auto &a : ParAlts(r)) {
        auto root = a.root;
        if (IsTemp(root)) continue;
        EachParBody([&](ParBody &b, size_t) {
            if (b.locals.count(owner(root))) return;
            b.written.insert(root);
            if (!a.exact) b.bounded.insert(root);
            for (auto &o : b.owned)
                for (auto &ob : o.roots.alts) o.written = o.written || ob.root == root;
        });
        outer(root, a.exact);
    }
    if (basevar) outer(basevar, true);
}

// A mention of a variable that is not the specialization's own: a free
// variable of a nested function, or a global whose contents can change. A
// marked loop's body that calls the function reads it there (CheckParBody).
inline void TypeCheck::NoteOuterRead(VarDef *vd) {
    auto sp = CurRealFrame().spec;
    if (!sp || !vd || IsTemp(vd)) return;
    // A const global that neither is nor holds a reference is static data.
    auto fixed = vd->type && vd->type->cq && !IsRefOrSlice(vd->type) && !HoldsPlainRef(vd->type);
    if (vd->isglobal ? !fixed : vd->ownerspec != sp) sp->outerreads.insert(vd);
}

inline void TypeCheck::NoteEffect(int bits) {
    if (!bits) return;
    if (auto sp = CurRealFrame().spec) sp->effects |= bits;
    if (auto sf = Writer()) sf->texteffects |= bits;
}

// The function whose text is being checked: of a block, the one it was
// written in. Null in a global's initializer.
inline SFunction *TypeCheck::Writer() {
    auto sf = frames.back().sf;
    return sf && sf->coro ? sf->coro : sf;
}

inline void TypeCheck::NoteOpaque() {
    if (auto sp = CurRealFrame().spec) sp->opaque = true;
}

// A call's effects are the caller's, but for the writes of the caller's
// own locals a nested callee reaches as free variables.
inline void TypeCheck::PropagateEffects(FnSpec *callee) {
    auto sp = CurRealFrame().spec;
    if (!sp || !callee || callee == sp) return;
    sp->callees.insert(callee);
    if (auto sf = Writer()) sf->textcalls.insert(callee);
    sp->effects |= callee->effects;
    sp->opaque = sp->opaque || callee->opaque;
    for (auto v : callee->outerwrites) {
        if (OutsideActivation(v)) {
            sp->outerwrites.insert(v);
            continue;
        }
        // A nested function's or a block's write into what a parameter of
        // this function stands for: a class this function writes, through
        // a load where the callee reached it only as a bound.
        auto o = v;
        while (o->componentowner) o = o->componentowner;
        if (!IsClassRoot(o) || ClassSpecOf(o) != sp) continue;
        sp->classwrites.insert(v);
        if (callee->outerbounds.count(v)) sp->classloadwrites.insert(v);
    }
    for (auto v : callee->outerreads)
        if (v->isglobal || v->ownerspec != sp) sp->outerreads.insert(v);
    for (auto v : callee->outerloads)
        if (OutsideActivation(v)) sp->outerloads.insert(v);
    for (auto v : callee->outerbounds)
        if (OutsideActivation(v)) sp->outerbounds.insert(v);
}

// The members of a recursive cycle reach one another, so what one does
// outside its activation, each of them does: their summaries are made one
// after every round, and the rounds go on until that one summary no longer
// grows (CheckSpecBody). True if it grew. The classes a member writes are
// its own parameters', not shared: a recursive callee is taken to write
// through whatever it is handed (NoteHeldArgs).
inline bool TypeCheck::ShareCycleEffects(FnSpec *head) {
    auto effects = 0;
    auto opaque = false;
    set<VarDef *> writes, reads, loads, bounds;
    for (auto m : head->cyclemembers) {
        effects |= m->effects;
        opaque = opaque || m->opaque;
        writes.insert(m->outerwrites.begin(), m->outerwrites.end());
        reads.insert(m->outerreads.begin(), m->outerreads.end());
        loads.insert(m->outerloads.begin(), m->outerloads.end());
        bounds.insert(m->outerbounds.begin(), m->outerbounds.end());
    }
    for (auto m : head->cyclemembers) {
        // Outside m's own activation, as OutsideActivation has it for the
        // body being checked.
        auto outside = [&](VarDef *v) {
            while (v->componentowner) v = v->componentowner;
            if (v->isglobal) return true;
            if (v->type) return v->ownerspec != m;
            return find(m->classroots.begin(), m->classroots.end(), v) == m->classroots.end();
        };
        m->effects |= effects;
        m->opaque = m->opaque || opaque;
        for (auto v : writes) if (outside(v)) m->outerwrites.insert(v);
        for (auto v : reads) if (outside(v)) m->outerreads.insert(v);
        for (auto v : loads) if (outside(v)) m->outerloads.insert(v);
        for (auto v : bounds) if (outside(v)) m->outerbounds.insert(v);
    }
    // What grows is counted in what the cycle's callers can name: a round
    // may make members anew, with variables and classes of their own.
    auto lasting = [&](VarDef *v) {
        while (v->componentowner) v = v->componentowner;
        if (v->isglobal) return true;
        for (auto m : head->cyclemembers) {
            if (v->type ? v->ownerspec == m
                        : find(m->classroots.begin(), m->classroots.end(), v) != m->classroots.end())
                return false;
        }
        return true;
    };
    auto size = (size_t)effects + (size_t)opaque;
    for (auto set : { &writes, &reads, &loads, &bounds })
        for (auto v : *set) size += lasting(v);
    auto grew = size != head->summarysize;
    head->summarysize = size;
    return grew;
}

// The specialization on the stack one of whose parameter classes cls is:
// the one being checked, that of a function around a nested one, or that of
// the caller a block's body is checked for.
inline FnSpec *TypeCheck::ClassSpecOf(VarDef *cls) {
    for (auto i = frames.size(); i-- > 0;) {
        auto s = frames[i].spec;
        if (s && find(s->classroots.begin(), s->classroots.end(), cls) != s->classroots.end())
            return s;
    }
    return nullptr;
}

// The frame of sp's own activation, not one of a function value written in
// its body (FrameOfSpec), which runs on top of the function it is passed to.
inline int TypeCheck::ActivationOf(FnSpec *sp) {
    for (auto i = (int)frames.size() - 1; i >= 0; i--)
        if (frames[i].spec == sp && !frames[i].isfunval) return i;
    return -1;
}

// Whether v roots storage outside the activation being checked, which its
// callers judge what it does to (FnSpec::outerwrites): a global, a variable
// of a function around a nested one or of the caller a block's body runs
// for, or what a parameter of one of those stands for.
inline bool TypeCheck::OutsideActivation(VarDef *v) {
    auto sp = CurRealFrame().spec;
    while (v->componentowner) v = v->componentowner;
    if (v->isglobal) return true;
    if (IsTemp(v)) return false;
    if (v->type) return v->ownerspec != sp;
    auto cs = ClassSpecOf(v);
    return cs && cs != sp;
}

inline VarDef *TypeCheck::AnyGlobal() {
    if (!anyglobal) {
        anyglobal = ast.NewVarDef();
        anyglobal->name = ast.Intern("a global declared later");
        anyglobal->isglobal = true;
    }
    return anyglobal;
}

// Whether a value of type t holds, by value, a reference or slice that
// loads writable (SlotLoadWritable): one in a slot not `const`.
inline bool TypeCheck::HoldsWritableSlot(TypeExpr *t) {
    switch (t->kind) {
        case TY_REF:
        case TY_SLICE: return !t->cq;
        case TY_ARRAY: return HoldsWritableSlot(t->arr->sub);
        default: return AnyField(t, [&](TypeExpr *ft) { return HoldsWritableSlot(ft); });
    }
}

// Whether a function handed a value of type t can come by a writable
// reference or slice loaded out of storage: one t holds, or one held in
// what t's references lead to, `const` being shallow (§9.5).
inline bool TypeCheck::LeadsToWritableSlot(TypeExpr *t) {
    if (HoldsWritableSlot(t)) return true;
    vector<TypeExpr *> reached;
    ReachedThroughRefs(t, reached);
    for (auto p : reached)
        if (HoldsWritableSlot(p)) return true;
    return false;
}

// The slice `view` that the slot a reference names holds, read through the
// reference (SlotView): a load out of storage, which the function's callers
// read through a call of it where the slot is outside its activation
// (FnSpec::outerloads), and which a marked loop's body does not own where
// the slot is storage it captures (ParLoaded).
inline void TypeCheck::ParSlotLoaded(const Roots &slot, Prov &view, Node *at) {
    if (slot.Any([&](const RootAlt &a) {
            return a.root && !IsTemp(a.root) && OutsideActivation(a.root);
        }))
        NoteOuterLoads(view);
    if (!CurParBody()) return;
    if (slot.Any([&](const RootAlt &a) {
            return a.root && !IsTemp(a.root) && ParCaptured(a.root);
        }))
        ParLoaded(view, at);
}

// The roots of r that lie outside the activation being checked, reached
// by other means than naming a variable there (a load out of storage, a
// call's result, what an argument holds): what a caller's marked loop
// reads through a call of this function (FnSpec::outerloads).
inline void TypeCheck::NoteOuterLoads(const Roots &r) {
    auto sp = CurRealFrame().spec;
    if (!sp) return;
    for (auto &a : ParAlts(r)) {
        if (IsTemp(a.root) || !OutsideActivation(a.root)) continue;
        sp->outerloads.insert(a.root);
        if (!a.exact) sp->outerbounds.insert(a.root);
    }
}

// Everything a function comes to by loading references out of what `held`
// names, and out of what those hold in turn: a holder's contents, those of
// a root struct's fields, the slice a slice variable is bound to, on to
// where no record says more and the root stands as a bound (HeldInAll).
// For distinct arguments and byte views, include what each bound leads to
// as well (`followbounds`).
inline Roots TypeCheck::ReachHeld(const Roots &held, bool followbounds) {
    vector<RootAlt> work(held.alts.begin(), held.alts.end());
    set<VarDef *> seen;
    Roots reach;
    reach.unknown = held.unknown;
    while (!work.empty()) {
        auto a = work.back();
        work.pop_back();
        reach.Add(a);
        auto r = a.root;
        if (!r || IsTemp(r) || (!a.exact && !followbounds) || !seen.insert(r).second) continue;
        // A parameter's class bounds its caller's contents. Stores through
        // the class in this activation can add new paths beyond that bound.
        if (followbounds) {
            for (auto c : r->components) if (c) work.push_back({ c, true });
            if (IsClassRoot(r)) {
                if (auto stores = containerstores.find(r))
                    for (auto k : *stores) {
                        auto &e = storeevents[k];
                        work.push_back({ e.root, e.exact });
                    }
                if (r->heldslice) {
                    NoteEnvRead(r->heldslice);
                    for (auto &n : r->heldslice->ref.alts) work.push_back(n);
                }
            } else if (r->componentowner) {
                NoteEnvRead(r);
                for (auto &n : r->contents.alts) work.push_back(n);
            }
        }
        if (IsBoundVar(r)) {
            if (r->refrootknown)
                for (auto &n : RefProvOf(r).alts) work.push_back(n);
            continue;
        }
        if (r->type && !HoldsPlainRef(r->type)) continue;
        Roots at;
        at.Set(r, true);
        for (auto &n : HeldInAll(at).alts) work.push_back(n);
    }
    return reach;
}

// Which of two roots a diagnostic names, where it names one of several: a
// variable before the stand-in for an unknown global, the program's own
// before std's, then the first in the source, so that the choice does not
// depend on the order the checker's sets hold them in.
inline bool TypeCheck::NamedBefore(VarDef *x, VarDef *y) {
    if ((x == anyglobal) != (y == anyglobal)) return y == anyglobal;
    auto sx = ast.StdlibFile(x->line.fileidx), sy = ast.StdlibFile(y->line.fileidx);
    if (sx != sy) return sy;
    if (x->line.fileidx != y->line.fileidx) return x->line.fileidx < y->line.fileidx;
    if (x->line.line != y->line.line) return x->line.line < y->line.line;
    return x->name < y->name;
}

// The alternatives of r as a marked loop's rules read them. A null one that
// only bounds is the globals (RootCandidates). One that only bounds at a
// variable of the activation being checked stands for what outlives that
// variable, which a call's result is where the callee loaded it out of an
// argument (RetAltVal): the variable, and what it holds, to any depth.
inline vector<RootAlt> TypeCheck::ParAlts(const Roots &r) {
    vector<RootAlt> out;
    auto sp = CurRealFrame().spec;
    for (auto &a : r.alts) {
        if (!a.root) {
            if (a.exact) continue;   // Static data.
            out.push_back({ AnyGlobal(), false });
            continue;
        }
        out.push_back(a);
        if (a.exact || IsTemp(a.root) || !a.root->type || a.root->isglobal ||
            a.root->ownerspec != sp)
            continue;
        Roots at;
        at.Set(a.root, true);
        for (auto &n : ReachHeld(at).alts) {
            if (n.root == a.root) continue;
            if (n.root) out.push_back({ n.root, false });
            else if (!n.exact) out.push_back({ AnyGlobal(), false });   // Else static data.
        }
    }
    return out;
}

// A reference or slice loaded out of storage, pointing where p says.
inline void TypeCheck::NoteLoaded(Prov &p, Node *at) {
    NoteOuterLoads(p);
    ParLoaded(p, at);
}

// The path stepped from a captured variable into a field of a root struct:
// that field's storage is what the mention reaches (ParBody::useroots).
inline void TypeCheck::ParUseRoots(LVal &lv) {
    if (!lv.paruse || lv.throughload) return;
    vector<VarDef *> roots;
    for (auto &a : lv.alts) {
        if (!a.root || !a.exact || !a.root->componentowner) return;
        roots.push_back(a.root);
    }
    if (roots.empty()) return;
    EachParBody([&](ParBody &b, size_t) { b.useroots[lv.paruse] = roots; });
}

// What a call does through the references and slices its arguments hold.
// The callee reaches them by loads out of what it is handed: out of a holder
// passed by value, out of the slot or holder a reference parameter names
// (its view), and out of the storage a reference or slice leads to where
// that holds references. Where it writes through one (FnSpec::classwrites),
// the caller's write is of what the argument holds, which its own callers
// judge in turn. Inside a marked loop's body, what an argument holds in
// storage the body captures is no iteration's own, whoever owns the
// argument: the callee reads it there, at any index (ParLoaded), and may
// not write it, which is judged once the body is checked
// (ParBody::heldargs).
inline void TypeCheck::NoteHeldArgs(FnSpec *spec, vector<Val> &argvals, Node *callnode) {
    if (spec->sf->isextern) return;
    auto pb = CurParBody();
    auto writes = [&](VarDef *cls, bool loadonly) {
        // A member of a recursive cycle reads its callees' summaries while
        // they are being made: it is taken to write.
        if (spec->sf->isrec || spec->incycle) return true;
        for (auto w : loadonly ? spec->classloadwrites : spec->classwrites)
            for (auto o = w; o; o = o->componentowner)
                if (o == cls) return true;
        return false;
    };
    for (size_t p = 0; p < spec->argtypes.size() && p < argvals.size() && p < spec->params.size();
         p++) {
        auto pt = spec->argtypes[p];
        auto isrs = IsRefOrSlice(pt);
        Roots held;
        VarDef *cls = nullptr;
        TypeExpr *of = nullptr;
        // Whether only a write the class merely bounds is one through a
        // load: a reference or slice the body may also write directly.
        auto loadonly = false;
        if (!isrs) {
            if (!HoldsPlainRef(pt)) continue;
            held = ContentsOf(argvals[p]);
            cls = ParamClass(spec, p);
            of = pt;
        } else if (auto vc = ViewClassOf(spec, p)) {
            held = argvals[p].held;
            cls = vc;
            of = PointeeOf(pt);
        } else {
            of = PointeeOf(pt);
            if (!of || (!HoldsPlainRef(of) && !HoldsRelRef(of))) continue;
            held = HeldInAll(argvals[p]);
            // A self-relative reference leads into the storage it lies in.
            if (HoldsRelRef(of)) held.Add(Bounds(argvals[p]));
            else loadonly = true;
            cls = ParamClass(spec, p);
        }
        if (held.None()) continue;
        held = ReachHeld(held);
        NoteOuterLoads(held);
        auto canwrite = cls && LeadsToWritableSlot(of);
        if (canwrite && writes(cls, loadonly)) NoteWrite(Bounds(held), nullptr);
        if (!pb) continue;
        Prov loaded;
        loaded.TakeAlts(held);
        ParLoaded(loaded, callnode);
        if (!loaded.parloaded) continue;
        pb->readvia.insert({ callnode, spec });
        if (!canwrite) continue;
        VarDef *into = nullptr;
        for (auto &a : ParAlts(held))
            if (!IsTemp(a.root) && ParCaptured(a.root) && (!into || NamedBefore(a.root, into)))
                into = a.root;
        pb->heldargs.push_back({ callnode, spec, cls, loadonly, into,
                                 string(spec->sf->params[p].name) });
    }
}

// A reference, slice or holder that a call inside a marked loop's body
// returns. It is the iteration's own only where every return gives a place
// inside what a writable argument names, exactly: not one the callee loaded
// out of the argument, nor a global's or an enclosing function's. Anything
// else is storage the body captures where its roots are, reached as a
// reference loaded out of storage is (ParLoaded).
inline void TypeCheck::ParCallResult(FnSpec *spec, const Roots &ret, vector<Val> &argvals, Val &v,
                                     Node *at) {
    if (!CurParBody()) return;
    auto own = [&](const RootAlt &alt) {
        if (!alt.root) return alt.exact;   // Static data.
        if (!alt.exact || alt.root->isglobal || alt.root->ownerspec) return false;
        auto found = false;
        for (size_t p = 0; p < spec->params.size() && p < argvals.size(); p++) {
            if (ProjectedFrom(alt.root, ViewClassOf(spec, p))) return false;
            if (!ProjectedFrom(alt.root, ParamClass(spec, p))) continue;
            auto pt = spec->argtypes[p];
            auto &a = argvals[p];
            if (!IsRefOrSlice(pt) || HoldsRelRef(PointeeOf(pt)) || !a.writable || a.parcapt ||
                a.parloaded)
                return false;
            found = true;
        }
        return found;
    };
    if (!ret.unknown && ret.All(own)) return;
    ParLoaded(v, at);
}

// Storage is typed: a reference or slice leads to values of its pointee
// type, laid down as that type, and nothing reads them as another, but for
// a bytes_of view, which is the bytes of an array of any type (§12). So
// what two references or slices lead to can be one storage only where one
// pointee type is, or holds by value, a value of the other's: a `u8[:]` and
// an `i64[:]` never are, a `Rec[:]` and a `u8[:]` are where a Rec holds u8s.
// The shrink rules rest on the same (CanContain, ShrinkMayFree), with the
// same exception.

// The type whose values a reference or slice parameter of type pt leads to,
// where that bounds the storage reached through the parameter: its pointee,
// if no reference of any kind is held in one, since where such a reference
// leads is storage of its own. Null otherwise.
inline TypeExpr *TypeCheck::FlatPointee(TypeExpr *pt) {
    if (!pt || !IsRefOrSlice(pt)) return nullptr;
    auto to = PointeeOf(pt);
    return to && !HoldsPlainRef(to) && !HoldsRelRef(to) ? to : nullptr;
}

inline bool TypeCheck::TypesOverlap(TypeExpr *a, TypeExpr *b) {
    return MayHoldValueOf(a, b) || MayHoldValueOf(b, a);
}

// Whether two arguments, by the types of their parameters alone, are two
// storages; neither may be a byte view.
inline bool TypeCheck::ApartByType(TypeExpr *pa, bool byteviewa, TypeExpr *pb, bool byteviewb) {
    if (byteviewa || byteviewb) return false;
    auto a = FlatPointee(pa), b = FlatPointee(pb);
    return a && b && !TypesOverlap(a, b);
}

// What the parameters of class cls lead to, where their types bound the
// storage its function reaches through the class (FlatPointee): false
// where one of them is a byte view or holds its references by value, whose
// storage is of any type. A byte view is part of the specialization's key
// (RootArg::byteview), so the answer holds for every call that reaches it.
// `sp`: the specialization whose class it is, the one being checked if null.
inline bool TypeCheck::ClassPointees(VarDef *cls, vector<TypeExpr *> &out, FnSpec *sp) {
    if (!sp) sp = CurRealFrame().spec;
    if (!sp || cls->contentbyteview) return false;
    for (size_t k = 1; k < sp->classroots.size(); k++) {
        if (sp->classroots[k] != cls) continue;
        for (size_t i = 0; i < sp->roots.size(); i++) {
            if (i < sp->views.size() && sp->views[i].cls == (int)k) return false;
            if (sp->roots[i].cls != (int)k) continue;
            auto to = sp->roots[i].byteview ? nullptr : FlatPointee(sp->argtypes[i]);
            if (!to) return false;
            out.push_back(to);
        }
    }
    return !out.empty();
}

// Whether the storage rooted at a and at b can be one. The fields of a
// root struct are storages of their own (RootComponent): two fields of one
// struct are apart, and a field is part of what its owner names whole;
// beyond that the owners decide (MayAliasOwners).
inline bool TypeCheck::MayAlias(VarDef *a, VarDef *b) {
    if (!a || !b) return false;   // Static data is never written.
    if (a == b) return true;
    if (IsTemp(a) || IsTemp(b)) return false;
    vector<VarDef *> pa, pb;
    for (auto v = a; v; v = v->componentowner) pa.insert(pa.begin(), v);
    for (auto v = b; v; v = v->componentowner) pb.insert(pb.begin(), v);
    for (size_t i = 1; i < pa.size() && i < pb.size(); i++)
        if (pa[i]->componentfield != pb[i]->componentfield &&
            TypeEq(pa[i]->componentbase, pb[i]->componentbase))
            return false;
    return MayAliasOwners(pa[0], pb[0]);
}

// Two parameter classes of one function are two call-site roots, which
// some call may hand one storage unless their types rule it out
// (ClassPointees) or either parameter is `distinct`, a claim every call
// site is checked for (GetOrCreateSpec). A class may stand for storage of
// any activation outside its function's, where the types allow it: a
// global's, a variable's of a function around a nested one or of the caller
// of a block, or what a parameter of one of those stands for, whatever is
// distinct, which is a claim about one call's arguments (§7.1). It never
// stands for a variable of its own function or of one inside it (§9.2).
inline bool TypeCheck::MayAliasOwners(VarDef *a, VarDef *b) {
    if (a == b) return true;
    // Any global's storage (AnyGlobal): what a global or a parameter may be.
    if (a == anyglobal || b == anyglobal) {
        auto o = a == anyglobal ? b : a;
        return o->isglobal || IsClassRoot(o);
    }
    auto ca = IsClassRoot(a), cb = IsClassRoot(b);
    auto overlap = [&](const vector<TypeExpr *> &xs, const vector<TypeExpr *> &ys) {
        for (auto x : xs)
            for (auto y : ys)
                if (TypesOverlap(x, y)) return true;
        return false;
    };
    if (ca && cb) {
        auto sa = ClassSpecOf(a), sb = ClassSpecOf(b);
        if (!sa || !sb) return true;
        if (sa == sb && (ClassDistinct(a, sa) || ClassDistinct(b, sb))) return false;
        vector<TypeExpr *> ta, tb;
        if (!ClassPointees(a, ta, sa) || !ClassPointees(b, tb, sb)) return true;
        return overlap(ta, tb);
    }
    if (ca || cb) {
        auto cls = ca ? a : b, g = ca ? b : a;
        auto sc = ClassSpecOf(cls);
        if (!sc) return true;
        if (g->isglobal) {
            // A class is written here, so it is not read-only storage.
            if (g->type && g->type->cq) return false;
        } else {
            // A variable of the class's own function, or of one inside it.
            auto fc = ActivationOf(sc), fg = g->ownerspec ? ActivationOf(g->ownerspec) : -1;
            if (g->ownerspec == sc || (fc >= 0 && fg > fc)) return false;
        }
        // A scalar is reached only through a reference parameter.
        auto scalar = g->type && (g->type->kind == TY_INT || g->type->kind == TY_FLT ||
                                  g->type->kind == TY_BOOL);
        if (!scalar) {
            // A variable that holds references is read through them into
            // storage its own type says nothing of.
            vector<TypeExpr *> pc;
            if (!g->type || HoldsPlainRef(g->type) || HoldsRelRef(g->type) ||
                !ClassPointees(cls, pc, sc))
                return true;
            return overlap(pc, { LoadType(g->type) });
        }
        // And then only where what the reference leads to can be, or hold,
        // a value of the variable's type; or through a reference that what
        // a parameter holds or leads to holds in turn, wherever that leads.
        for (size_t k = 1; k < sc->classroots.size(); k++)
            if (sc->classroots[k] == cls)
                for (size_t i = 0; i < sc->roots.size(); i++) {
                    if (i < sc->views.size() && sc->views[i].cls == (int)k) return true;
                    if (sc->roots[i].cls != (int)k) continue;
                    auto to = FlatPointee(sc->argtypes[i]);
                    if (!to) return true;
                    if (sc->argtypes[i]->kind == TY_REF && TypesOverlap(to, g->type)) return true;
                }
        return false;
    }
    return false;
}

// Two alternatives of where a use or a write may reach. One that only
// bounds names a scope, not storage: what it stands for outlives its root,
// so it may be anything at least as outer, a global's storage for a null
// one. A parameter's class bounds what its callers hold in any case, which
// MayAliasOwners judges.
inline bool TypeCheck::MayAliasAlts(const RootAlt &a, const RootAlt &b) {
    auto ra = !a.root && !a.exact ? AnyGlobal() : a.root;
    auto rb = !b.root && !b.exact ? AnyGlobal() : b.root;
    if (!ra || !rb) return false;
    auto owner = [](VarDef *v) {
        while (v->componentowner) v = v->componentowner;
        return v;
    };
    // A field of a root struct that only bounds stands for what outlives
    // the field, the other fields of its struct among it.
    if (!a.exact) ra = owner(ra);
    if (!b.exact) rb = owner(rb);
    if (MayAlias(ra, rb)) return true;
    auto reaches = [&](VarDef *bound, VarDef *o) {
        if (IsTemp(bound) || IsTemp(o)) return false;
        bound = owner(bound);
        o = owner(o);
        if (IsClassRoot(bound) || bound == anyglobal) return false;
        if (IsClassRoot(o)) return true;
        return Depth(bound) >= Depth(o);
    };
    return (!a.exact && reaches(ra, rb)) || (!b.exact && reaches(rb, ra));
}

// As the marked loop's body pb reached the two roots (ParBody::bounded).
inline bool TypeCheck::MayAliasIn(ParBody &pb, VarDef *a, VarDef *b) {
    return MayAliasAlts({ a, !pb.bounded.count(a) }, { b, !pb.bounded.count(b) });
}

// The parameter of specialization sp, the one being checked if null, whose
// class root is cls, or -1 (the first of them, where a call handed one
// storage to several).
inline int TypeCheck::ClassParam(VarDef *cls, FnSpec *sp) {
    if (!sp) sp = CurRealFrame().spec;
    if (!sp) return -1;
    for (size_t k = 1; k < sp->classroots.size(); k++)
        if (sp->classroots[k] == cls)
            for (size_t i = 0; i < sp->roots.size(); i++)
                if (sp->roots[i].cls == (int)k) return (int)i;
    return -1;
}

inline bool TypeCheck::ClassDistinct(VarDef *cls, FnSpec *sp) {
    if (!sp) sp = CurRealFrame().spec;
    if (!sp) return false;
    auto i = ClassParam(cls, sp);
    return i >= 0 && (size_t)i < sp->sf->params.size() && sp->sf->params[(size_t)i].isdistinct;
}

// A root as a diagnostic names it: the parameter it is the class of, with
// its function where that is not the one being checked, or the variable.
inline string TypeCheck::ClassParamName(VarDef *w) {
    auto base = w;
    while (base->componentowner) base = base->componentowner;
    if (!IsClassRoot(base)) return string(w->name);
    auto sp = ClassSpecOf(base);
    auto i = sp ? ClassParam(base, sp) : -1;
    if (i < 0 || (size_t)i >= sp->params.size()) return "a parameter";
    auto name = cat("parameter ", sp->params[(size_t)i]->name);
    if (sp != CurRealFrame().spec) name = cat(name, " of ", sp->sf->name);
    return w == base ? name : cat(w->name, " (", name, ")");
}

// The body once checked: what it and its callees do beside writing what
// they own (§11.3), the reductions'
// other mentions, and the race a free read of a captured array that may
// alias a written one would be.
inline void TypeCheck::CheckParBody(ForLoop *x, ParBody &pb) {
    auto what = ParName(x);
    auto owner = [](VarDef *v) { return v->isglobal ? "program" : "function"; };
    function<void(Node *)> walk = [&](Node *n) {
        if (!n) return;
        if (auto vd = Is<VarDecl>(n))
            for (auto d : vd->defs)
                if (d && d->type && ClassOf(d->type) != SC_FIXED)
                    Error(n, cat(d->name, " is a variable-size local: the body of a ", what,
                                 " keeps fixed-size locals only, which need no data stack "
                                 "(§11.3); size the output from the input and write into a "
                                 "chunk of it instead"));
        if (n->nftemp)
            Error(n, cat("this expression makes a variable-size temporary, which needs a data "
                         "stack: the body of a ", what, " is stackless (§11.3)"));
        if (auto c = Is<Call>(n)) {
            if (c->builtin >= 0)
                if (auto e = BuiltinEffects(c->builtin))
                    Error(n, cat(builtindefs[c->builtin].name, " ", EffectName(e),
                                 ": the iterations of a ", what,
                                 " have no effect but their writes (§11.3)"));
            // Into anything but a grow-only array, format renders a
            // structure, or what a format overload takes, in a builder of
            // its own on a data stack, which the body has none of.
            if (c->builtin == B_FORMAT) {
                auto an = c->ArgNodes();
                for (size_t i = 1; i < an.size(); i++) {
                    auto t = an[i]->exprtype;
                    if (!t) continue;
                    if (t->kind == TY_REF) t = t->ref->sub;
                    auto text = t->kind == TY_INT || t->kind == TY_FLT || t->kind == TY_BOOL ||
                                (t->kind == TY_ARRAY && IsU8(t->arr->sub)) ||
                                (t->kind == TY_SLICE && IsU8(t->sub));
                    auto overloaded = false;
                    for (auto &fs : c->fmtspecs) overloaded = overloaded || TypeEq(fs.first, t);
                    if (!text || overloaded)
                        Error(an[i], cat("format renders a ", TypeStr(t), " in a builder of its "
                                         "own, which needs a data stack: the body of a ", what,
                                         " is stackless (§11.3), so format its numbers and "
                                         "strings one by one"));
                }
            }
            // The body of a simd for is inlined whole, so that the C compiler
            // sees one loop (§11.3): no call in it may be one no inliner
            // removes.
            auto simd = (x->par & PF_SIMD) != 0;
            if (simd && !c->dispatch.empty())
                Error(n, cat("this call is dispatched over an enum's variants at run time, "
                             "which cannot be inlined: the body of a ", what,
                             " is inlined whole (§11.3)"));
            auto callee = [&](FnSpec *k) {
                if (!k) return;
                if ((x->par & PF_PAR) && (k->effects & E_MAIN_THREAD))
                    Error(n, cat(k->sf->name, " requires the main thread, but an iteration of a ",
                                 what, " may run on another thread (§11.3)"));
                if (k->sf->isextern) {
                    if (!k->sf->ispure)
                        Error(n, cat("extern fn ", k->sf->name, " is not declared pure: the "
                                     "iterations of a ", what, " call only functions without "
                                     "effects (§11.3, §7.10)"));
                    return;
                }
                if (simd) {
                    if (k->sf->isrec)
                        Error(n, cat(k->sf->name, " is recursive, which no inliner removes: the "
                                     "body of a ", what, " is inlined whole (§11.3), so call it "
                                     "outside the loop, or write the loop inside it"));
                    if (k->sf->issimd)
                        Error(n, cat(k->sf->name, " is a simd fn, whose call picks a version at "
                                     "run time and cannot be inlined: the body of a ", what,
                                     " is inlined whole (§11.3), so make the loop's own function "
                                     "the simd fn, or call it outside the loop"));
                    if (k->opaque)
                        Error(n, cat(k->sf->name, " reaches a call no inliner removes, of a "
                                     "recursive fn, a simd fn or one dispatched over variants: "
                                     "the body of a ", what, " is inlined whole (§11.3)"));
                }
                if (auto effects = k->effects & ~E_MAIN_THREAD)
                    Error(n, cat(k->sf->name, " ", EffectName(effects), ": the iterations of a ",
                                 what, " have no effect but their writes (§11.3)"));
                if (!k->needs.empty())
                    Error(n, cat(k->sf->name, " returns from a function outside the loop "
                                 "(return ... from), which no iteration of a ", what,
                                 " may do (§11.3)"));
                // One of them is named: the program's own before std's, the
                // first in the source, whatever order the set holds them in.
                VarDef *wv = nullptr;
                for (auto v : k->outerwrites)
                    if (ParCaptured(v) && (!wv || NamedBefore(v, wv))) wv = v;
                if (wv)
                    Error(n, cat(k->sf->name, " writes ", ClassParamName(wv),
                                 ", which the enclosing ", owner(wv), " owns: the iterations "
                                 "of a ", what, " write only what they own (§11.3)"));
                // What the callee names of the captured variables and the
                // globals, the body reads at the call, at any index, and so
                // what it reaches there through references loaded out of
                // storage.
                for (auto v : k->outerreads)
                    if (ParCaptured(v)) {
                        pb.freeuses[v].push_back(n);
                        pb.readvia[n] = k;
                    }
                for (auto v : k->outerloads)
                    if (ParCaptured(v)) {
                        pb.loadeduses[v].push_back(n);
                        if (k->outerbounds.count(v)) pb.bounded.insert(v);
                        pb.readvia[n] = k;
                    }
            };
            callee(c->spec);
            for (auto d : c->dispatch) callee(d);
            for (auto &fs : c->fmtspecs) callee(fs.second);
        }
        RunChildren(n, walk);
    };
    walk(x->body);
    x->reductions = pb.reductions;
    if (x->Outlined()) {
        if (!CurRealFrame().spec)
            Error(x, cat("this ", what, " needs an enclosing function (§11.3): put the loop in a "
                         "function and call it from the global initializer"));
        ast.hasoutlinedloops = true;
    }
    for (auto &o : pb.owned)
        if (o.part)
            ParInvariant(pb, o.part, o.shape.starts_with("chunk_at") ? "the bounds of a chunk_at"
                                                                     : "the count of a chunk");
    // A callee handed what holds a reference or slice into captured storage
    // writes through none of them: the argument is the iteration's, what it
    // holds is not.
    for (auto &h : pb.heldargs) {
        auto writes = h.callee->sf->isrec || h.callee->incycle;
        for (auto w : h.loadonly ? h.callee->classloadwrites : h.callee->classwrites)
            for (auto o = w; o; o = o->componentowner) writes = writes || o == h.cls;
        if (!writes) continue;
        // A coroutine's resume is handed its frame.
        auto where = h.param.ends_with("#") ? string("its frame")
                                            : cat("what its parameter ", h.param, " is handed");
        Error(h.call, cat(h.callee->sf->name, " writes through a reference or slice held in ",
                          where, ", into ",
                          h.into ? ClassParamName(h.into) : "the enclosing function's storage",
                          ", which no iteration of this ", what, " owns: owning an element or "
                          "chunk does not extend to what the references and slices stored in it "
                          "point at (§11.3); declare the field const where it is only read"));
    }
    // This loop inside another marked loop: what its iterations write at
    // their index is one array for all of them, so it has to be the own of
    // an iteration of the outer loop, something declared in that loop's
    // body or reached through its element or chunk. Written into what the
    // outer loop only captures, every iteration of that loop would write the
    // same elements.
    for (auto k = parbodies.size() - 1; k-- > 0 && parbodies[k].frame == pb.frame;) {
        auto &e = parbodies[k];
        for (auto &o : pb.owned) {
            if (!o.written || o.seq || !o.var || !ParCapturedIn(e, o.var)) continue;
            if (k < 32 && (o.outer >> k & 1)) continue;
            Error(o.at, cat(o.path, " is written at the index of this ", what, ", which is inside a ",
                            ParName(e.loop), ": every iteration of that loop would write those "
                            "same elements. An iteration of the outer loop owns the element at "
                            "its own index, a chunk at it, and what its body declares (§11.3), so "
                            "take ", o.var->name, "'s element or chunk for it ahead of this loop "
                            "and write into that"));
        }
    }
    // What to do where two roots that may be one storage are not two
    // parameters of this function, which `distinct` tells apart: `distinct`
    // is checked between the arguments of one call (§7.1), and says nothing
    // of a global the body names, of a variable of the function around a
    // nested one or of the caller of a block, or of another function's
    // parameter; and a `let` global's contents are as writable through a
    // view as a `var`'s. `written`: the body writes the root that is no
    // parameter.
    auto base = [](VarDef *v) {
        while (v->componentowner) v = v->componentowner;
        return v;
    };
    auto current = CurRealFrame().spec;
    auto ownclass = [&](VarDef *v) { return IsClassRoot(base(v)) && ClassSpecOf(base(v)) == current; };
    auto fix = [&](VarDef *a, VarDef *b, bool written) -> string {
        if (ownclass(a) && ownclass(b)) return "declare one of the two parameters distinct (§7.1), ";
        if (!ownclass(a) && !ownclass(b)) {
            // Two parameters of one function around this one.
            auto sa = IsClassRoot(base(a)) ? ClassSpecOf(base(a)) : nullptr;
            auto sb = IsClassRoot(base(b)) ? ClassSpecOf(base(b)) : nullptr;
            return sa && sa == sb ? cat("declare one of the two parameters of ", sa->sf->name,
                                        " distinct (§7.1), ")
                                  : string();
        }
        auto g = base(ownclass(a) ? b : a);
        if (g == anyglobal) return "";
        if (IsClassRoot(g))
            return "a parameter may view what another function's parameter does whatever is "
                   "distinct (§7.1), ";
        if (!g->isglobal)
            return cat("a parameter may view a variable of the function around this one, or of "
                       "the caller of a block, whatever is distinct (§7.1), so pass ", g->name,
                       " as a parameter, ");
        auto asconst = g->isvar || written
                           ? string() : cat("declare ", g->name, " const if nothing writes it, ");
        return cat("a parameter may view a global's storage whatever is distinct (§7.1), so ",
                   asconst, "pass ", g->name, " as a parameter, ");
    };
    // What the iterations own is of one array's own storage: an array is
    // owned one way, and two arrays owned at the index, either of them
    // written, must be two storages, since equal indices into two views of
    // one storage need not be one element. Two paths from one variable
    // that crossed no view are two of its fields.
    for (size_t i = 0; i < pb.owned.size(); i++) {
        auto &p = pb.owned[i];
        for (size_t j = 0; j < i; j++) {
            auto &q = pb.owned[j];
            if (p.path == q.path) {
                if (p.chunk != q.chunk)
                    Error(p.at, cat(p.path, " is both indexed and chunked at the iteration's index "
                                    "in this ", what, ": the iterations own an element of an "
                                    "array or a chunk of it, not both (§11.3)"));
                if (p.chunk && p.shape != q.shape)
                    Error(p.at, cat(p.path, " is chunked as ", q.shape, " and as ", p.shape,
                                    " in this ", what, ": the chunks of one array are disjoint "
                                    "only within one partition (§11.3)"));
                // The same text is the same partition where it is of names
                // alone; two calls may give two counts.
                if (p.chunk && p.at != q.at && (p.partcalls || q.partcalls))
                    Error(p.at, cat(p.path, " is chunked as ", p.shape, " in two places of this ",
                                    what, ", and the count or the bounds are a call's result, "
                                    "which need not be the same twice: the chunks of one array "
                                    "are disjoint only within one partition (§11.3), so compute "
                                    "it once, before the loop"));
                continue;
            }
            if (!p.view && !q.view && p.var && p.var == q.var) continue;
            if (!p.written && !q.written) continue;
            for (auto &a : p.roots.alts)
                for (auto &b : q.roots.alts) {
                    if (!MayAliasAlts(a, b)) continue;
                    Error(p.at, cat(q.path, " and ", p.path, " are both owned at the iteration's "
                                    "index in this ", what, ", but ",
                                    a.root && a.root == b.root
                                        ? cat("both view ", ClassParamName(a.root))
                                        : "may view the same storage",
                                    ": equal indices into two views need not be one element "
                                    "(§11.3); ",
                                    a.root && b.root
                                        ? fix(a.root, b.root, ownclass(a.root) ? q.written : p.written)
                                        : string(),
                                    "index one array for both, or view two arrays"));
                }
        }
    }
    // The first conflict found is the one reported: the captured variables
    // are taken in the order of their first uses and the written roots in
    // that of their declarations, parameters first, so that the report does
    // not depend on where the checker's records lie in memory. A reduction
    // is written by every iteration, whatever else reaches it.
    auto before = [](const Line &a, const Line &b) {
        if (a.fileidx != b.fileidx) return a.fileidx < b.fileidx;
        return a.line != b.line ? a.line < b.line : a.col < b.col;
    };
    vector<VarDef *> written(pb.written.begin(), pb.written.end());
    for (auto &r : pb.reductions)
        if (!pb.written.count(r.first)) written.push_back(r.first);
    std::stable_sort(written.begin(), written.end(), [&](VarDef *a, VarDef *b) {
        auto ia = ownclass(a) ? ClassParam(base(a)) : 1 << 30;
        auto ib = ownclass(b) ? ClassParam(base(b)) : 1 << 30;
        if (ia != ib) return ia < ib;
        if (before(a->line, b->line) || before(b->line, a->line)) return before(a->line, b->line);
        return a->name < b->name;
    });
    using Uses = pair<VarDef *, const vector<Node *> *>;
    auto inorder = [&](const map<VarDef *, vector<Node *>> &m) {
        vector<Uses> out;
        for (auto &[v, uses] : m)
            if (!uses.empty()) out.push_back({ v, &uses });
        std::stable_sort(out.begin(), out.end(), [&](const Uses &a, const Uses &b) {
            auto la = (*a.second)[0]->line, lb = (*b.second)[0]->line;
            if (before(la, lb) || before(lb, la)) return before(la, lb);
            return a.first->name < b.first->name;
        });
        return out;
    };
    for (auto &[v, usesp] : inorder(pb.freeuses)) {
        auto &uses = *usesp;
        if (auto op = pb.Reduction(v)) {
            for (auto u : uses)
                if (!pb.reductionwrites.count(u))
                    Error(u, cat(v->name, " is accumulated with ", ReduceOpName(*op), " in this ",
                                 what, ", so its value is final only after the loop: the body "
                                 "may not read it (§11.3)"));
            continue;
        }
        vector<RootAlt> whole;
        if (IsRefOrSlice(v->type)) {
            for (auto &a : RefProvOf(v).alts) whole.push_back(a);
        } else {
            whole.push_back({ v, true });
        }
        for (auto u : uses) {
            // The field of a root struct a use steps into is all it reaches.
            auto roots = whole;
            auto field = pb.useroots.find(u);
            if (field != pb.useroots.end()) {
                roots.clear();
                for (auto r : field->second) roots.push_back({ r, true });
            }
            // A use that is a call: the function called names the variable.
            auto via = pb.readvia.find(u);
            auto name = field != pb.useroots.end() && field->second.size() == 1
                            ? string(field->second[0]->name) : string(v->name);
            auto subject = via == pb.readvia.end()
                               ? name : cat(via->second->sf->name, " reads ", name, ", which");
            auto remedy = via == pb.readvia.end()
                              ? "read it only at the iteration's index, or take what you need from "
                                "it before the loop"
                              : "hand it what the iteration owns, or take what it needs before the "
                                "loop";
            for (auto w : written)
                for (auto &ra : roots) {
                    auto r = !ra.root && !ra.exact ? AnyGlobal() : ra.root;
                    if (!r) continue;
                    if (!MayAliasAlts({ r, ra.exact && !pb.bounded.count(r) },
                                      { w, !pb.bounded.count(w) }))
                        continue;
                    if (r == w)
                        Error(u, cat(subject, " is storage the iterations of this ", what,
                                     " write (§11.3): ", remedy));
                    Error(u, cat(subject, " may alias ", ClassParamName(w),
                                 ", which the iterations of this ", what, " write (§11.3): ",
                                 fix(r, w, ownclass(r)), remedy));
                }
        }
    }
    // A read through a reference or slice loaded out of storage reaches
    // what no iteration owns (ParLoaded): it must be nothing they write.
    for (auto &[r, usesp] : inorder(pb.loadeduses)) {
        auto &uses = *usesp;
        auto via = pb.readvia.find(uses[0]);
        auto subject = via == pb.readvia.end() ? string("this reads")
                                               : cat(via->second->sf->name, " reads");
        for (auto w : written) {
            if (!MayAliasIn(pb, r, w)) continue;
            auto f = r == w ? string() : fix(r, w, ownclass(r));
            Error(uses[0], cat(subject, " through a reference or slice loaded out of storage, "
                               "into ", ClassParamName(r),
                               r == w ? "" : cat(", which may alias ", ClassParamName(w)),
                               ", which the iterations of this ", what, " write (§11.3): owning "
                               "an element or chunk does not extend to what the references and "
                               "slices stored in it point at; ",
                               r == w ? "" : cat(f, "or "),
                               "take what you need from it before the loop"));
        }
    }
}

}  // namespace goose
