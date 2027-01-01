// Goose compiler — the typechecker's types (definitions of TypeCheck members,
// typecheck.h): struct and enum instantiation with the size classes and
// placement rules (§1.1, §3.4), type validation, the pending `var x = []`
// array (§4.2), the small type views and conversions, pool-relative
// references (§3.9), and the read-back roots of §9.5.
#pragma once

namespace goose {

// ------------------------------------------------------------------
// Struct/enum instantiation, size classes (§1.1), and placement rules
// (§3.4). Field types are substituted with the instance's own bindings
// only (bindonly), so a stray name in a declaration errors cleanly.

inline TypeExpr *TypeCheck::LookupBindingOuter(string_view name) {
    if (extrabindings)
        for (auto &[n, t] : *extrabindings) if (n == name) return t;
    if (ownexclude)
        for (auto &g : *ownexclude) if (g.name == name) return nullptr;
    if (bindonly || frames.empty()) return nullptr;
    return LookupBinding(name);
}

inline void TypeCheck::BindGenerics(vector<GenericParam> &generics, vector<TypeExpr *> &args,
                                    string_view what, string_view name, Line l,
                                    vector<pair<string_view, TypeExpr *>> &out) {
    if (args.size() != generics.size())
        Error(l, cat(what, " ", name, " takes ", (int64_t)generics.size(),
                     " type argument(s), ", (int64_t)args.size(), " given"));
    for (size_t i = 0; i < generics.size(); i++)
        out.push_back({ generics[i].name, args[i] });
}

// A generic type must reach finitely many instantiations (§3.2), but fields
// naming its declaration again with a larger type argument each round would
// instantiate it without end, each instance needed by the one before. As for
// polymorphic recursion (§7.8), t's instance is refused where the chain of
// instantiations that led to it holds MAXNESTEDSPECS of its declaration.
inline void TypeCheck::LimitNestedInsts(TypeExpr *t) {
    auto decl = [](TypeExpr *x) -> const void * {
        return x->kind == TY_STRUCT ? (const void *)x->struc->st : x->enu->en;
    };
    vector<TypeExpr *> nested;
    for (auto c : typechain) if (decl(c) == decl(t)) nested.push_back(c);
    if ((int)nested.size() < MAXNESTEDSPECS) return;
    string s = "instantiating ";
    DumpShort(s, t);
    Append(s, " would chain more than ", MAXNESTEDSPECS, " instantiations of ",
           t->kind == TY_STRUCT ? t->struc->st->qname : t->enu->en->qname,
           ", each needed by the one before (");
    for (auto j = 0; j < 3; j++) {
        DumpShort(s, nested[j]);
        s += ", ";
    }
    s += "...): a generic type must reach a finite set of instantiations (§3.2)";
    Error(t->line, s);
}

// An instance found again, unless the error of another root cut its build
// short (StructInst::failed): what that error reported stands for this use
// too, and the root making it ends here, silently.
template<typename Inst> Inst *Reused(Inst *inst) {
    if (inst->failed) throw Abandoned {};
    return inst;
}

inline StructInst *TypeCheck::GetStructInst(TypeExpr *t) {
    auto st = t->struc->st;
    // What a coroutine's state holds is asked for: its frame is laid out.
    if (st->stateof) SettleFrame(st->stateof, t->line);
    if (t->struc->inst) return Reused(t->struc->inst);
    for (auto inst : st->insts)
        if (TypeArgsEq(inst->args, t->struc->args)) return Reused(t->struc->inst = inst);
    LimitNestedInsts(t);
    auto inst = ast.NewStructInst();
    inst->st = st;
    if (st->isroot) {
        inst->sclass = SC_ROOT;
        // There is no single byte image, even if every component is flat.
        inst->flat = false;
    }
    inst->args = t->struc->args;
    auto recurses = MayRecurse(t);
    inst->run = { &st->fields, &inst->ftypes, recurses };
    st->insts.push_back(inst);
    t->struc->inst = inst;
    vector<pair<string_view, TypeExpr *>> bindings;
    BindGenerics(st->generics, inst->args, "struct", st->name, t->line, bindings);
    WithBindings(bindings, [&]() {
        for (auto &f : st->fields)
            inst->ftypes.push_back(f.ispad ? nullptr : Subst(f.type));
    });
    if (st->coro) BeginFrameInst(inst, t->line, bindings);
    // Ordinary structs have one packed region and at most one resizable
    // tail. Root fields have independent storage, so neither their order
    // nor their size classes change the owner's SC_ROOT classification.
    auto lastreal = LastRealField(st->fields);
    typechain.push_back(t);
    FreshQuery fq;
    BeginTypeBuild();
    if (recurses) recursing.building++;
    for (auto i = 0; i < (int)st->fields.size(); i++) {
        if (st->isroot && st->fields[i].ispad)
            Error(st->line, "root structs have no packed byte layout; padding belongs inside a component");
        if (st->fields[i].ispad) continue;
        // A frame's state is fixed-size, and laid out by its body's check.
        if (st->fields[i].hidden) continue;
        auto ft = inst->ftypes[i];
        ValidateType(ft, st->line, VT_FIELD);
        if (auto zs = ZeroSizeKind(ft))
            Error(st->line, cat("field ", st->fields[i].name, " of struct ", st->name,
                                " cannot be ", zs, ": ", TypeStr(ft), " (§3.4)"));
        if (st->coro) {
            // A frame is a fixed-size value that may be dropped or copied.
            if (ClassOf(ft) != SC_FIXED)
                Error(st->line, cat("parameter ", st->fields[i].name, " of coro fn ", st->name,
                                    " is a ", TypeStr(ft), ", which is not fixed-size: a "
                                    "coroutine's frame holds its parameters, so take it by "
                                    "reference (§7.16)"));
        }
        if (!recurses) AddFieldFacts(inst, i);
        auto c = ClassOf(ft);
        if (c == SC_RESIZABLE && !st->isroot) {
            // A pad after the tail too: its bytes would lie where the tail
            // grows.
            if (i + 1 < (int)st->fields.size())
                Error(st->line, cat("resizable field ", st->fields[i].name, " of struct ",
                                    st->name, " must be the final field",
                                    i == lastreal ? ", with no pad after it" : "",
                                    "; use root struct for independently stored fields"));
            inst->sclass = SC_RESIZABLE;
        } else if (c == SC_VARIABLE && inst->sclass == SC_FIXED) {
            inst->sclass = SC_VARIABLE;
        }
    }
    if (inst->sclass == SC_RESIZABLE) {
        auto fo = true;
        for (auto i = 0; i < (int)st->fields.size(); i++) {
            if (st->fields[i].ispad) continue;
            auto ft = inst->ftypes[i];
            if (i == lastreal)
                fo &= ft->kind == TY_ARRAY ||
                      (ft->kind == TY_STRUCT && GetStructInst(ft)->frameobj);
            else
                fo &= ClassOf(ft) == SC_FIXED && !HasRelRefT(ft);
        }
        inst->frameobj = fo;
    }
    if (!recurses) CheckLinearHolder(inst);
    inst->validated = true;
    typechain.pop_back();
    if (recurses) {
        inst->pending = true;
        recursing.structs.push_back(inst);
        EndRecursiveBuild();
    }
    EndTypeBuild();
    return inst;
}

// What a struct holds by its field i: linear values, checked, frames, and
// anything that is not flat.
inline void TypeCheck::AddFieldFacts(StructInst *inst, int i) {
    auto st = inst->st;
    auto ft = inst->ftypes[i];
    if (HoldsLinear(ft)) {
        if (st->coro)
            Error(st->line, cat("parameter ", st->fields[i].name, " of coro fn ", st->name,
                                " holds a linear value (", TypeStr(ft), "): a frame may be "
                                "dropped or copied, so a coroutine borrows what it works on "
                                "(§7.16)"));
        ValidateLinearField(ft, st->fields[i], cat("struct ", st->name), st->line, st->isroot);
        inst->holdslinear = true;
    }
    // Whether a frame is flat its layout says, later (IsFlat).
    if (HoldsFrame(ft)) inst->hasframe = true;
    else inst->flat = inst->flat && IsFlat(ft);
}

// take() and replace() exchange a linear field where it lies, as a C
// member: the struct around it has a C layout of its own.
inline void TypeCheck::CheckLinearHolder(StructInst *inst) {
    auto st = inst->st;
    if (inst->holdslinear && !st->isroot && inst->sclass != SC_FIXED)
        Error(st->line, cat("struct ", st->name, " holds linear values, so it must be fixed-size: "
                            "keep its variable-size fields in a struct of their own"));
}

inline EnumInst *TypeCheck::GetEnumInst(TypeExpr *t) {
    auto en = t->enu->en;
    if (t->enu->inst) return Reused(t->enu->inst);
    for (auto inst : en->insts)
        if (TypeArgsEq(inst->args, t->enu->args)) return Reused(t->enu->inst = inst);
    LimitNestedInsts(t);
    auto inst = ast.NewEnumInst();
    inst->en = en;
    inst->args = t->enu->args;
    en->insts.push_back(inst);
    t->enu->inst = inst;
    vector<pair<string_view, TypeExpr *>> bindings;
    BindGenerics(en->generics, inst->args, "enum", en->name, t->line, bindings);
    WithBindings(bindings, [&]() {
        for (auto &v : en->variants) {
            inst->vftypes.emplace_back();
            for (auto &f : v.fields)
                inst->vftypes.back().push_back(f.ispad ? nullptr : Subst(f.type));
        }
    });
    auto recurses = MayRecurse(t);
    for (size_t vi = 0; vi < en->variants.size(); vi++)
        inst->runs.push_back({ &en->variants[vi].fields, &inst->vftypes[vi], recurses });
    inst->vbuilt.assign(en->variants.size(), 0);
    typechain.push_back(t);
    FreshQuery fq;
    BeginTypeBuild();
    if (recurses) recursing.building++;
    for (size_t vi = 0; vi < en->variants.size(); vi++) BuildVariant(inst, vi);
    inst->validated = true;
    typechain.pop_back();
    if (recurses) {
        inst->pending = true;
        recursing.enums.push_back(inst);
        EndRecursiveBuild();
    }
    EndTypeBuild();
    if (!recurses) CheckResizableSelfRel(inst);
    return inst;
}

inline void TypeCheck::CheckResizableSelfRel(EnumInst *inst) {
    auto en = inst->en;
    // A whole assignment may replace a resizable ADT's variant (§4.4), so its
    // payloads bind by value only (§8.1), and a copy does not keep
    // self-relative references (§3.9): nothing could read those of a payload
    // that binds. A resizable payload, which does not bind at all yet
    // (CheckMatch), is left alone.
    if (inst->selfrel && inst->varclass == SC_RESIZABLE) {
        auto resizable = [&](size_t vi) {
            return AnyFieldOf(RunsOf(inst, (int)vi),
                              [&](TypeExpr *ft) { return ClassOf(ft) == SC_RESIZABLE; });
        };
        size_t tail = 0;
        while (!resizable(tail)) tail++;
        for (size_t vi = 0; vi < en->variants.size(); vi++)
            if (!resizable(vi) &&
                AnyFieldOf(RunsOf(inst, (int)vi), [&](TypeExpr *ft) { return HasRelRefT(ft); }))
                Error(en->line, cat("enum ", TypeStr(ast.EnumOf(en, inst->args, false, en->line)),
                                    " is resizable (its variant ", en->variants[tail].name,
                                    "'s payload is), so a whole assignment may replace its "
                                    "variant (§4.4) and its payloads bind only by value (§8.1); "
                                    "the payload of its variant ", en->variants[vi].name,
                                    " holds self-relative references, which a copy does not "
                                    "keep (§3.9): make them plain or `in pool` references"));
    }
}

// A variant's payload is validated where the enum's build reaches the
// variant, or earlier where a payload of the same enum holds the variant
// type by value (ValidateType).
inline void TypeCheck::BuildVariant(EnumInst *inst, size_t vi) {
    if (inst->vbuilt[vi]) return;
    inst->vbuilt[vi] = 1;
    auto en = inst->en;
    auto &v = en->variants[vi];
    auto lastreal = LastRealField(v.fields);
    for (auto i = 0; i < (int)v.fields.size(); i++) {
        if (v.fields[i].ispad) continue;
        auto ft = inst->vftypes[vi][i];
        ValidateType(ft, en->line, VT_FIELD);
        if (auto zs = ZeroSizeKind(ft))
            Error(en->line, cat("field ", v.fields[i].name, " of variant ", en->name, ".", v.name,
                                " cannot be ", zs, ": ", TypeStr(ft), " (§3.4)"));
        if (!inst->runs[vi].recursive) AddFieldFacts(inst, vi, i);
        auto c = ClassOf(ft);
        if (c == SC_RESIZABLE) {
            if (i + 1 < (int)v.fields.size())
                Error(en->line, cat("resizable field ", v.fields[i].name, " of variant ",
                                    en->name, ".", v.name, " must be the final field",
                                    i == lastreal ? ", with no pad after it" : ""));
            inst->varclass = SC_RESIZABLE;
        }
        if (c != SC_FIXED) inst->allfixed = false;
    }
    inst->vbuilt[vi] = 2;
}

// What an enum holds by field i of its variant vi: no linear value, and
// self-relative references, frames, and anything that is not flat.
inline void TypeCheck::AddFieldFacts(EnumInst *inst, size_t vi, int i) {
    auto en = inst->en;
    auto &v = en->variants[vi];
    auto ft = inst->vftypes[vi][i];
    // A match binds a fixed-mode payload by value, and a whole assignment
    // replaces a variant: both would copy or drop what the payload holds.
    if (HoldsLinear(ft))
        Error(en->line, cat("field ", v.fields[i].name, " of variant ", en->name, ".", v.name,
                            " holds a linear value (", TypeStr(ft), "): an enum's payloads "
                            "cannot hold linear values; keep it in a struct field"));
    if (HasRelRefT(ft)) inst->selfrel = true;
    if (HoldsFrame(ft)) inst->hasframe = true;
    else inst->flat = inst->flat && IsFlat(ft);
}

// Whether t may be a type that holds itself by value (§3.4), or hold one: by
// the declarations t names, whose fields name others. A declaration's own
// fields name what it always holds, and a type argument what an instance of
// it may.
inline bool TypeCheck::MayRecurse(TypeExpr *t) {
    if (!t) return false;
    auto args = [&](const vector<TypeExpr *> &ts) {
        for (auto a : ts) if (MayRecurse(a)) return true;
        return false;
    };
    auto fields = [&](const vector<Field> &fs) {
        for (auto &f : fs) if (!f.ispad && MayRecurse(f.type)) return true;
        return false;
    };
    auto decl = [&](Recurses &known, auto walk) {
        if (known == RC_UNKNOWN) {
            known = RC_WALKING;
            known = walk() ? RC_YES : RC_NO;
        }
        return known != RC_NO;   // Met again on the way: a cycle.
    };
    switch (t->kind) {
        case TY_ARRAY: return MayRecurse(t->arr->sub);
        case TY_VARIANT: return MayRecurse(t->var->adt);
        case TY_STRUCT: {
            auto st = t->struc->st;
            // A coroutine's state is known by its body only (CoroInst), and a
            // frame is fixed-size, which no type holding itself is.
            if (st->stateof || st->coro) return false;
            return decl(st->recurses, [&]() { return fields(st->fields); }) || args(t->struc->args);
        }
        case TY_ENUM: {
            auto en = t->enu->en;
            return decl(en->recurses, [&]() {
                for (auto &v : en->variants) if (fields(v.fields)) return true;
                return false;
            }) || args(t->enu->args);
        }
        default: return false;
    }
}

// Whether t is an instance whose fields are still being validated, which only
// a type it holds by value asks.
inline bool TypeCheck::Unfinished(TypeExpr *t) {
    if (t->kind == TY_VARIANT) {
        auto inst = GetEnumInst(t->var->adt);
        return inst->vbuilt[inst->en->VariantIndex(t->var->variant)] == 1;
    }
    if (t->kind == TY_STRUCT) {
        auto inst = GetStructInst(t);
        return !inst->validated && !inst->st->stateof;
    }
    return t->kind == TY_ENUM && !GetEnumInst(t)->validated;
}

// Every one of the instances just built must have a value that ends (§3.4):
// a struct or a variant has one where all its fields do, and an enum where
// some variant does. An array of any length may be empty.
inline void TypeCheck::ValuesEnd() {
    set<const FieldRun *> open;   // The ones not known to end.
    for (auto si : recursing.structs) open.insert(&si->run);
    for (auto ei : recursing.enums) for (auto &run : ei->runs) open.insert(&run);
    auto ends = [&](TypeExpr *t) {
        if (t->kind != TY_STRUCT && t->kind != TY_ENUM && t->kind != TY_VARIANT) return true;
        for (auto &run : FieldRuns(t)) if (!open.count(&run)) return true;
        return FieldRuns(t).empty();
    };
    auto endless = [&](const FieldRun *run) -> TypeExpr * {
        for (auto ft : *run->ftypes) if (ft && !ends(ft)) return ft;
        return nullptr;
    };
    for (auto changed = true; changed;) {
        changed = false;
        for (auto it = open.begin(); it != open.end();) {
            if (endless(*it)) {
                ++it;
            } else {
                it = open.erase(it);
                changed = true;
            }
        }
    }
    if (open.empty()) return;
    // From one of them, the outermost first, by way of a field that does not
    // end each time, to one met before.
    const FieldRun *run = nullptr;
    auto first = [&](const FieldRun &r) { if (!run && open.count(&r)) run = &r; };
    for (auto i = recursing.structs.size(); i--;) first(recursing.structs[i]->run);
    for (auto i = recursing.enums.size(); i--;) for (auto &r : recursing.enums[i]->runs) first(r);
    set<const FieldRun *> met { run };
    for (;;) {
        auto t = endless(run);
        run = &FieldRuns(t).front();
        if (met.insert(run).second) continue;
        auto line = t->line;
        string name;
        if (t->kind == TY_STRUCT) {
            line = t->struc->st->line;
            name = cat("struct ", t->struc->st->name, " contains itself by value");
        } else if (t->kind == TY_ENUM) {
            line = t->enu->en->line;
            name = cat("enum ", t->enu->en->name, " contains itself by value in each variant");
        } else {
            line = t->var->adt->enu->en->line;
            name = cat("variant ", TypeStr(t), " contains itself by value");
        }
        Error(line, cat(name, ", so no value of it would ever end (§3.4)"));
    }
}

// Which variants hold their enum directly, and the size class of the types
// that hold themselves that way: what was assumed of it while they were
// being built (ClassOf).
inline void TypeCheck::HeldDirectly() {
    set<const FieldRun *> seen;
    // A value of type t holds one of the instance x's outside of arrays.
    function<bool(TypeExpr *, const void *)> holds = [&](TypeExpr *t, const void *x) {
        if (t->kind == TY_STRUCT && GetStructInst(t) == x) return true;
        if (t->kind == TY_ENUM && GetEnumInst(t) == x) return true;
        if (t->kind != TY_STRUCT && t->kind != TY_ENUM && t->kind != TY_VARIANT) return false;
        for (auto &run : FieldRuns(t))
            if (seen.insert(&run).second)
                for (auto ft : *run.ftypes) if (ft && holds(ft, x)) return true;
        return false;
    };
    auto itself = [&](const FieldRun &run, const void *x) {
        seen.clear();
        for (auto ft : *run.ftypes) if (ft && holds(ft, x)) return true;
        return false;
    };
    auto fits = [&](SizeClass c, Line l, const char *what, string_view name) {
        if (c == SC_RESIZABLE)
            Error(l, cat(what, name, " holds itself by value, so it cannot be resizable: hold a "
                         "T[] where it has a T[>..], filled where it is built (§3.4)"));
    };
    for (auto ei : recursing.enums) {
        vector<uint8_t> self;
        for (auto &run : ei->runs) self.push_back(itself(run, ei));
        if (find(self.begin(), self.end(), 1) == self.end()) continue;
        fits(ei->varclass, ei->en->line, "enum ", ei->en->name);
        ei->holdsself = std::move(self);
    }
    for (auto si : recursing.structs)
        if (itself(si->run, si)) fits(si->sclass, si->st->line, "struct ", si->st->name);
}

// Whether bytes all zero are a value of the flat type t: every ADT in it is
// at its first variant, which must not be one that holds the ADT itself, as
// that one stores the size of what it holds.
inline bool TypeCheck::ZeroEnds(TypeExpr *t, string &why) {
    if (t->kind == TY_ARRAY)
        return t->arr->akind != A_FIXED || !ArraySize(t->arr) || ZeroEnds(t->arr->sub, why);
    if (t->kind != TY_STRUCT && t->kind != TY_ENUM && t->kind != TY_VARIANT) return true;
    if (t->kind == TY_ENUM) {
        auto ei = GetEnumInst(t);
        if (ei->runs.empty()) {
            why = cat(TypeStr(t), " has no variants");
            return false;
        }
        if (!ei->holdsself.empty() && ei->holdsself[0]) {
            why = cat("the first variant of ", TypeStr(t),
                      " holds the enum itself, so declare another one first");
            return false;
        }
    }
    for (auto ft : *FieldRuns(t).front().ftypes) if (ft && !ZeroEnds(ft, why)) return false;
    return true;
}

// The outermost of the instances that may lead back to themselves is built:
// every one of them has its size class, which no array's elements bear on, so
// the elements that waited are checked now, and the types those build.
// Then what the instances hold is collected until it no longer changes, as
// each may hold every other, and the rules about that are checked.
inline void TypeCheck::EndRecursiveBuild() {
    if (recursing.building > 1) {
        recursing.building--;
        return;
    }
    for (size_t i = 0; i < recursing.elems.size(); i++) {
        auto [t, l, chain] = recursing.elems[i];
        swap(typechain, chain);
        ValidateType(t->arr->sub, l, VT_ELEM);
        swap(typechain, chain);
        if (ClassOf(t->arr->sub) == SC_RESIZABLE)
            Error(l, cat("array elements may not be resizable: ", TypeStr(t->arr->sub),
                         "; a type holding an array of its own type holds it as a ",
                         TypeStr(t->arr->sub), "[], filled where it is built (§3.4)"));
    }
    ValuesEnd();
    HeldDirectly();
    // The target is a struct or enum instance, or the run of a particular
    // variant. A whole enum can hold any one of its variants.
    function<bool(TypeExpr *, const void *)> holds = [&](TypeExpr *t, const void *x) {
        if (t->kind == TY_ARRAY) return holds(t->arr->sub, x);
        if (t->kind == TY_STRUCT && GetStructInst(t) == x) return true;
        if (t->kind == TY_ENUM && GetEnumInst(t) == x) return true;
        if (t->kind == TY_VARIANT || t->kind == TY_ENUM)
            for (auto &run : FieldRuns(t)) if (&run == x) return true;
        return AnyField(t, [&](TypeExpr *ft) { return holds(ft, x); });
    };
    for (auto si : recursing.structs)
        si->recursive = AnyFieldOf(RunsOf(si), [&](TypeExpr *ft) { return holds(ft, si); });
    for (auto ei : recursing.enums) {
        ei->recursive = AnyFieldOf(RunsOf(ei), [&](TypeExpr *ft) { return holds(ft, ei); });
        for (auto &run : ei->runs)
            run.recursivevariant = AnyFieldOf({ &run, 1 },
                                               [&](TypeExpr *ft) { return holds(ft, &run); });
    }
    for (auto changed = true; changed;) {
        changed = false;
        auto collect = [&](auto inst, bool &linear) {
            auto flat = inst->flat, hasframe = inst->hasframe, waslinear = linear;
            EachFieldAgain(RunsOf(inst), [&](TypeExpr *ft) {
                linear = linear || HoldsLinear(ft);
                if (HoldsFrame(ft)) inst->hasframe = true;
                else inst->flat = inst->flat && IsFlat(ft);
            });
            changed = changed || flat != inst->flat || hasframe != inst->hasframe ||
                      waslinear != linear;
        };
        for (auto si : recursing.structs) collect(si, si->holdslinear);
        // One holding a linear value is an error, below.
        auto linear = true;
        for (auto ei : recursing.enums) collect(ei, linear);
    }
    for (auto &[t, l, chain] : recursing.elems) NoFixedLinearElems(t, l);
    for (auto si : recursing.structs) {
        for (auto i = 0; i < (int)si->ftypes.size(); i++) if (si->ftypes[i]) AddFieldFacts(si, i);
        CheckLinearHolder(si);
    }
    for (auto ei : recursing.enums) {
        for (size_t vi = 0; vi < ei->vftypes.size(); vi++)
            for (auto i = 0; i < (int)ei->vftypes[vi].size(); i++)
                if (ei->vftypes[vi][i]) AddFieldFacts(ei, vi, i);
        CheckResizableSelfRel(ei);
    }
    for (auto si : recursing.structs) si->pending = false;
    for (auto ei : recursing.enums) ei->pending = false;
    recursing = {};
}

// The outermost instance validates the pointees its build left, and those
// the instances they build leave in turn, which join the end of the list:
// it still counts as building, so they wait too.
inline void TypeCheck::EndTypeBuild() {
    if (typesbuilding == 1) {
        for (size_t i = 0; i < laterpointees.size(); i++) {
            auto [t, l, chain] = laterpointees[i];
            swap(typechain, chain);
            ValidatePointee(t, l);
            swap(typechain, chain);
        }
        laterpointees.clear();
    }
    typesbuilding--;
}

inline TypeCheck::DefaultScope::DefaultScope(TypeCheck &t, FnSpec *env, Line callline) : tc(t) {
    Frame f;
    f.spec = tc.CurRealFrame().spec;
    f.lexspec = env;
    f.isfunval = true;  // Effects belong to the caller, lexical lookup does not.
    f.isdefault = true;
    f.scopebase = (int)tc.scopes.size();
    f.varbase = (int)tc.vars.size();
    f.callline = callline;
    f.bodyidx = (int)tc.outerbodies.size();
    tc.frames.push_back(f);
}

// Defaults are checked at their execution sites, after the surrounding
// globals have initialized, with the actual destination and live values:
// that of `field`, for literal sl building an `owner`.
inline Val TypeCheck::CheckDefaultInit(Node *&n, TypeExpr *ft, TypeExpr *owner,
                                       const StructLit *sl, const Field &field) {
    EachDefaultInPlace([&](Frame &fr) {
        if (fr.defaultfield == &field)
            Error(sl, cat("the default of field ", field.name, " of ",
                          LitTypeStr(fr.defaultlit, fr.defaultowner),
                          " leads to this construction of ", LitTypeStr(sl, owner),
                          ", which takes it again (§3.2)"));
    });
    auto t = owner->kind == TY_VARIANT ? owner->var->adt : owner;
    auto env = ast.NewFunValEnv();
    if (t->kind == TY_STRUCT)
        BindGenerics(t->struc->st->generics, t->struc->args, "struct", t->struc->st->name,
                     n->line, env->bindings);
    else
        BindGenerics(t->enu->en->generics, t->enu->args, "enum", t->enu->en->name,
                     n->line, env->bindings);
    DefaultScope ds(*this, env, Line {});
    auto &fr = frames.back();
    fr.defaultfield = &field;
    fr.defaultlit = sl;
    fr.defaultowner = owner;
    return CheckValue(n, ft);
}

inline Call *TypeCheck::DefaultCall(TypeExpr *t, Line line) {
    auto c = ast.New<Call>(line, ast.New<Ident>(line, "::default"));
    c->tyargs.push_back(t);
    c->implicit = true;
    return c;
}

// The default value of a type that has one (HasDefault), as the expression
// that builds it where a literal's `..` or a global's missing initializer
// asks for it: null for an optional reference; default<T>() of another
// fixed-size type; otherwise `[]`, 0 for a varint, or a literal of the
// struct, variant or first variant that fills in its own fields the same way.
inline Node *TypeCheck::DefaultValue(TypeExpr *t, Line line) {
    if (t->kind == TY_REF || IsIndexOpt(t)) return ast.New<NullLit>(line);
    if (ClassOf(t) == SC_FIXED) return DefaultCall(t, line);
    switch (t->kind) {
        case TY_ARRAY: return ast.New<ArrayLit>(line);
        case TY_INT:   return ast.New<IntLit>(line, 0);
        default: {
            auto lt = t->kind == TY_ENUM
                          ? ast.VariantTypeOf(t, &t->enu->en->variants[0], line) : t;
            auto sl = ast.New<StructLit>(line, lt);
            sl->defaultall = true;
            sl->implicit = true;
            return sl;
        }
    }
}

inline span<const FieldRun> TypeCheck::FieldRuns(TypeExpr *t) {
    switch (t->kind) {
        case TY_STRUCT: return RunsOf(GetStructInst(t));
        case TY_ENUM: return RunsOf(GetEnumInst(t));
        case TY_VARIANT: {
            auto inst = GetEnumInst(t->var->adt);
            return RunsOf(inst, inst->en->VariantIndex(t->var->variant));
        }
        default: return {};
    }
}

inline SizeClass TypeCheck::ClassOf(TypeExpr *t) {
    switch (t->kind) {
        case TY_INT:  return t->intstorage == IS_VARINT ? SC_VARIABLE : SC_FIXED;
        case TY_REF:
            // A varint-width relative reference is varint-encoded storage,
            // so it makes its container variable-class like any varint (§3.6).
            return t->ref->lenstorage == IS_VARINT ? SC_VARIABLE : SC_FIXED;
        case TY_FLT: case TY_BOOL: case TY_SLICE: return SC_FIXED;
        case TY_STRUCT: {
            auto inst = GetStructInst(t);
            // Still being validated = the struct (transitively) contains
            // itself by value. Its values end only if a variable-mode ADT
            // is on the way (ValuesEnd), so it is variable-size, and not
            // more than that (HeldDirectly). A coroutine's state is
            // fixed-size whatever its layout check finds, and unvalidated
            // until that is done.
            return Unfinished(t) ? SC_VARIABLE : inst->sclass;
        }
        case TY_ENUM: {
            if (!t->enu->varmode) return SC_FIXED;
            auto inst = GetEnumInst(t);
            return Unfinished(t) ? SC_VARIABLE : inst->varclass;
        }
        case TY_ARRAY:
            switch (t->arr->akind) {
                case A_FIXED:   return SC_FIXED;
                case A_VAR:     return SC_VARIABLE;
                case A_LIMITED: return ArraySize(t->arr) >= 0 ? SC_FIXED : SC_VARIABLE;
                default:        return SC_RESIZABLE;
            }
        case TY_VARIANT: {
            auto c = SC_FIXED;
            EachField(t, [&](TypeExpr *ft) { c = std::max(c, ClassOf(ft)); });
            return c;
        }
        default: return SC_FIXED;
    }
}

// Flat (§1.1): no references, slices, or relative references at any depth,
// and no obligation, which the receiving program could not discharge.
inline bool TypeCheck::IsFlat(TypeExpr *t) {
    if (t->lq) return false;
    switch (t->kind) {
        case TY_REF: case TY_SLICE: return false;
        case TY_STRUCT: {
            auto si = GetStructInst(t);
            return si->hasframe ? FlatWithFrames(si) : si->flat;
        }
        case TY_ENUM: {
            auto ei = GetEnumInst(t);
            if (!ei->flat || !ei->hasframe) return ei->flat;
            return !AnyFieldOf(RunsOf(ei), [&](TypeExpr *ft) {
                return HoldsFrame(ft) && !IsFlat(ft);
            });
        }
        case TY_ARRAY:  return IsFlat(t->arr->sub);
        case TY_VARIANT: return !AnyField(t, [&](TypeExpr *ft) { return !IsFlat(ft); });
        default: return true;
    }
}

// Whether t, or a type a value of it reaches through references, slices,
// arrays and fields, satisfies pred. Each struct, enum and variant type is
// entered once, as a recursive type reaches itself again; a variant type
// apart from its enum, since entering it walks that variant's payload only.
inline bool TypeCheck::Reaches(TypeExpr *t, const function<bool(TypeExpr *)> &pred) {
    set<pair<void *, void *>> seen;
    function<bool(TypeExpr *)> walk = [&](TypeExpr *t) -> bool {
        if (pred(t)) return true;
        switch (t->kind) {
            case TY_REF: return walk(t->ref->sub);
            case TY_SLICE: return walk(t->sub);
            case TY_ARRAY: return walk(t->arr->sub);
            case TY_STRUCT: case TY_ENUM: case TY_VARIANT: {
                auto key = t->kind == TY_STRUCT ? pair<void *, void *>(GetStructInst(t), nullptr)
                           : t->kind == TY_ENUM ? pair<void *, void *>(GetEnumInst(t), nullptr)
                           : pair<void *, void *>(GetEnumInst(t->var->adt), t->var->variant);
                if (!seen.insert(key).second) return false;
                auto found = false;
                EachFieldAgain(FieldRuns(t), [&](TypeExpr *ft) { found = found || walk(ft); });
                return found;
            }
            default: return false;
        }
    };
    return walk(t);
}

// Whether a value of type t holds an index or bound type at any depth,
// through references and slices too: what may not reach code that neither
// keeps the array's length nor is checked against it (§3.11).
inline bool TypeCheck::HoldsIndexT(TypeExpr *t, bool growonly) {
    return Reaches(t, [&](TypeExpr *x) {
        if (x->kind != TY_INT || !x->ix) return false;
        if (!growonly) return true;
        auto at = x->ix->arr ? x->ix->arr->type : nullptr;
        return !at || !IsArrayKind(at, A_FIXED);
    });
}

// Whether a value of type t can hold a plain reference or a slice at any
// depth -- the only kinds that can point into an arbitrary array. A
// self-relative reference points within its own root array and an
// `in pool` one into its named global pool, so a structure linked only by
// those (a node pool) can never hold a reference into some other local.
inline bool TypeCheck::HoldsPlainRef(TypeExpr *t) {
    if (!t) return false;
    switch (t->kind) {
        case TY_REF: return t->ref->lenstorage < 0;
        case TY_SLICE: return true;
        case TY_STRUCT: case TY_ENUM: case TY_VARIANT: case TY_ARRAY:
            if (auto known = holdsplainref.find(t)) {
                assert(recursivewalks.open || *known == HoldsPlainRefWalk(t));
                return *known;
            }
            if (typesbuilding || recursivewalks.open || !stabletypes.Ready(t))
                return HoldsPlainRefWalk(t);
            {
                auto r = HoldsPlainRefWalk(t);
                holdsplainref[t] = r;
                return r;
            }
        default: return false;
    }
}

inline bool TypeCheck::HoldsPlainRefWalk(TypeExpr *t) {
    if (t->kind == TY_ARRAY) return HoldsPlainRef(t->arr->sub);
    return AnyField(t, [&](TypeExpr *ft) { return HoldsPlainRef(ft); });
}

// Whether a value of type t is meaningful as bytes on their own
// (docs/implementation.md §6.9): plain references and slices are
// addresses, and an `in pool` offset is measured from a named global's base,
// so none of the three survives leaving the program. Self-relative
// references do, which is the whole point.
inline bool TypeCheck::ImageSafe(TypeExpr *t, string &why) {
    if (ClassOf(t) == SC_ROOT) {
        why = "a root owner has no contiguous byte image; serialize its fields separately";
        return false;
    }
    if (t->lq) {
        why = cat(TypeStr(t), " is a linear value, whose obligation an image would copy");
        return false;
    }
    switch (t->kind) {
        case TY_SLICE:
            why = cat(TypeStr(t), " is a slice, which is an address");
            return false;
        case TY_REF:
            if (t->ref->lenstorage < 0) {
                why = cat(TypeStr(t), " is a plain reference, which is an address");
                return false;
            }
            if (t->ref->pool) {
                why = cat(TypeStr(t), " is measured from ", t->ref->pool->name,
                          ", not from the image");
                return false;
            }
            return true;
        case TY_ARRAY: return ImageSafe(t->arr->sub, why);
        case TY_FN:
            why = "function values are addresses";
            return false;
        default: return !AnyField(t, [&](TypeExpr *ft) { return !ImageSafe(ft, why); });
    }
}

// The extra thing a *verifier* needs on top of ImageSafe: every
// self-relative reference in the image must point at an element start, so
// its pointee has to be the element type itself, or one variant of it. A
// reference into a field of an element would need every valid address of
// that type enumerated, which v1 does not do.
inline bool TypeCheck::VerifiableElem(TypeExpr *t, TypeExpr *elem, string &why) {
    if (t->lq) {
        why = cat(TypeStr(t), " is a linear value, which an image cannot create");
        return false;
    }
    switch (t->kind) {
        case TY_REF: {
            if (!ImageSafe(t, why)) return false;
            auto p = t->ref->sub;
            if (TypeEq(p, elem)) return true;
            auto adt = p->kind == TY_VARIANT ? AdtOf(p) : nullptr;
            if (adt && elem->kind == TY_ENUM && SameAdt(adt, elem)) return true;
            why = cat(TypeStr(t), " points at ", TypeStr(p), ", not at an element of the "
                      "array or one of its variants");
            return false;
        }
        case TY_STRUCT: case TY_ENUM: case TY_VARIANT:
            // What a coroutine's body knows of its locals at a yield no
            // verifier could establish of the bytes of a frame.
            if (t->kind == TY_STRUCT && t->struc->st->coro) {
                why = cat(TypeStr(t), " is a coroutine's frame, whose state only its body "
                          "writes");
                return false;
            }
            return !AnyField(t, [&](TypeExpr *ft) { return !VerifiableElem(ft, elem, why); });
        case TY_ARRAY: return VerifiableElem(t->arr->sub, elem, why);
        default: return ImageSafe(t, why);
    }
}

// Does a type hold a relative reference at any depth (§3.9)? Such a field
// names an element of the array a verified image loaded, wherever the value
// carrying it ends up.
inline bool TypeCheck::HoldsRelRef(TypeExpr *t) {
    switch (t->kind) {
        case TY_REF: return t->ref->lenstorage >= 0;
        case TY_STRUCT: case TY_ENUM: case TY_VARIANT:
            return AnyField(t, [&](TypeExpr *ft) { return HoldsRelRef(ft); });
        case TY_ARRAY: return HoldsRelRef(t->arr->sub);
        default: return false;
    }
}

// Does a type have a default value (§4.2)? Everything does except a
// non-optional reference, which has nothing to point at, an enum without
// variants, which has no value at all, and anything containing either
// without a declared field default. default<T>() gives it for a fixed-size
// T only; DefaultValue builds it for any.
inline bool TypeCheck::HasDefault(TypeExpr *t, string &why) {
    // A linear value's default is the one that holds nothing: a null, an
    // empty slice.
    if (t->lq && !LinearEmptyable(t)) {
        why = cat(TypeStr(t), " is a linear value with no empty state: only what produces "
                  "one makes one");
        return false;
    }
    switch (t->kind) {
        case TY_INT:
            // The array may be empty, so not even 0 is an index of it (§3.11).
            if (t->ix && !t->ix->opt) {
                why = cat(TypeStr(t), " has no value every state of ", t->ix->arr->name,
                          " allows");
                return false;
            }
            return true;
        case TY_FLT: case TY_BOOL: case TY_SLICE: return true;
        case TY_REF:
            if (t->ref->optional) return true;
            why = cat(TypeStr(t), " is a non-optional reference");
            return false;
        case TY_STRUCT: case TY_ENUM: case TY_VARIANT: {
            auto runs = FieldRuns(t);
            auto filled = [&](const FieldRun &run, string &reason) {
                for (size_t i = 0; i < run.fields->size(); i++) {
                    auto &f = (*run.fields)[i];
                    if (f.ispad || f.defaultval) continue;
                    if (!HasDefault((*run.ftypes)[i], reason)) {
                        reason = cat("field ", f.name, " has no declared default and ", reason);
                        return false;
                    }
                }
                return true;
            };
            if (t->kind != TY_ENUM) {
                for (auto &run : runs) if (!filled(run, why)) return false;
                return true;
            }
            if (runs.empty()) {
                why = cat(TypeStr(t), " has no variants");
                return false;
            }
            // Variant 0 is the default variant.
            auto inst = GetEnumInst(t);
            if (find(defaulting.begin(), defaulting.end(), inst) != defaulting.end()) {
                why = cat(TypeStr(t), " is the type itself, whose default would never end");
                return false;
            }
            Saved<vector<EnumInst *>> within(defaulting, defaulting);
            defaulting.push_back(inst);
            if (filled(runs[0], why)) return true;
            auto &variants = t->enu->en->variants;
            why = cat("the default of ", TypeStr(t), " is its first variant, ", variants[0].name,
                      ", whose ", why);
            // Where only the order of the variants is in the way, say so.
            string unused;
            for (size_t i = 1; i < runs.size() && defaulting.size() == 1; i++) {
                if (!filled(runs[i], unused)) continue;
                why += cat("; ", variants[i].name,
                           " has a default, which would be used if it were declared first");
                break;
            }
            return false;
        }
        case TY_ARRAY:
            if (t->arr->akind != A_FIXED) return true;   // Empty.
            return HasDefault(t->arr->sub, why);
        default:
            why = cat(TypeStr(t), " has no default value");
            return false;
    }
}

// ------------------------------------------------------------------
// `var out = [];` (§4.2): a grow-only array whose element type is still
// to be learned. The placeholder element is a private void type, so the
// pending array is recognizable by kind alone; the first push, append or
// assignment into the variable overwrites it in place, which completes the
// type everywhere it was already recorded (the VarDef, every Ident
// checked so far, the literal itself), since all of them share the one
// TypeExpr object.

inline TypeExpr *TypeCheck::PendingArray(Line l) {
    return ast.ArrayOf(ast.NewType(TY_VOID, l), A_GROW, l);
}

// Distinct from an empty array literal's `void[0]`, which is fixed-size.
inline bool TypeCheck::IsPendingArray(TypeExpr *t) {
    return t && t->kind == TY_ARRAY && t->arr->akind == A_GROW && t->arr->sub->kind == TY_VOID;
}

// An empty array literal's `void[0]`: a [] that nothing gave an element type,
// or a construct whose branches are all such literals.
inline bool TypeCheck::IsUntypedEmptyArray(const TypeExpr *t) {
    return t && t->kind == TY_ARRAY && t->arr->akind == A_FIXED && t->arr->sub->kind == TY_VOID;
}

// A [] that nothing gave an element type, taken by `use`, which gives it none
// either: only a destination's array type does, or the first push into a
// `var` it initializes (§4.2).
inline void TypeCheck::NoUntypedEmptyArray(const Val &v, Node *at, string_view use) {
    if (IsUntypedEmptyArray(v.type))
        Error(at, cat("cannot infer the element type of []: ", use, " gives it none (§4.2)"));
}

// The element type an argument value supplies to a pending array: a
// string literal makes it an array of owned strings (u8[]), the natural
// element to be pushing literals into; [] and null say nothing.
inline TypeExpr *TypeCheck::PendingElemFrom(const Val &av, Node *at) {
    if (av.emptyarr || av.isnull || av.type->kind == TY_VOID || av.type == fntype)
        Error(at, "cannot infer the element type of this array from this value");
    if (av.strlit) return ast.ArrayOf(ast.inttypes[IS_U8], A_VAR, at->line);
    return av.type;
}

// The element type a sequence value (an array, slice or string literal
// being appended or assigned whole) supplies to a pending array.
inline TypeExpr *TypeCheck::PendingElemFromSeq(const Val &av, Node *at) {
    auto t = av.type;
    TypeExpr *elem = nullptr;
    if (t->kind == TY_ARRAY) elem = t->arr->sub;
    else if (t->kind == TY_SLICE) elem = t->sub;
    if (av.strlit) elem = ast.inttypes[IS_U8];
    if (!elem || av.emptyarr)
        Error(at, "cannot infer the element type of this array from this value");
    return elem;
}

inline void TypeCheck::CompletePending(TypeExpr *arrt, TypeExpr *elem, Line l) {
    arrt->arr->sub = elem;
    ValidateType(arrt, l, VT_LOCAL);
    auto pool = pendingpools.find(arrt);
    if (pool != pendingpools.end() && ClassOf(elem) != SC_FIXED)
        Error(l, cat(pool->second->reusable == RU_SLICES ? "reusable[]" : "reusable",
                     " applies to grow-only arrays of fixed-size elements (§5.4), and this "
                     "makes ", pool->second->name, " a ", TypeStr(arrt)));
}

inline void TypeCheck::RequireComplete(TypeExpr *t, Line l) {
    if (IsPendingArray(t))
        Error(l, "the element type of this array is not known yet (it was declared "
                 "with `= []`): push or append into it first, or annotate the "
                 "declaration");
}

inline bool TypeCheck::HoldsLinear(TypeExpr *t) {
    if (t->lq) return true;
    switch (t->kind) {
        case TY_STRUCT: return GetStructInst(t)->holdslinear;
        case TY_ARRAY: return HoldsLinear(t->arr->sub);
        default: return false;   // An enum's payloads hold none (BuildVariant).
    }
}

inline bool TypeCheck::LinearEmptyable(TypeExpr *t) {
    if (t->lq) return t->kind == TY_SLICE || IsOptional(t);
    // A struct's linear fields all are (ValidateLinearField); an array's elements
    // leave it one at a time.
    return t->kind == TY_STRUCT && !t->struc->st->isroot && GetStructInst(t)->holdslinear;
}

// What `linear` may qualify, and where such a type may stand.
inline void TypeCheck::ValidateLinear(TypeExpr *t, Line l, int pos) {
    auto ok = t->kind == TY_SLICE || t->kind == TY_STRUCT ||
              (t->kind == TY_REF && t->ref->lenstorage != IS_VARINT) ||
              (t->kind == TY_INT && t->intstorage != IS_VARINT && !t->ix);
    if (t->kind == TY_STRUCT && t->struc->st->isroot) ok = false;
    if (!ok)
        Error(l, cat("linear qualifies a reference, a slice, a struct or an integer handle, not ",
                     TypeStr(ast.BorrowedOf(t)),
                     IsRelRef(t) ? ": a linear relative link has a fixed width" : ""));
    if (pos == VT_GLOBAL && !LinearEmptyable(t))
        Error(l, cat("a global of type ", TypeStr(t), " would hold its obligation for good: a "
                     "global has no scope exit, and nothing could consume it; keep it in a "
                     "local, or declare a linear T? or linear T[:], which take() can empty"));
}

// A field holding a linear value: one a take() can leave empty, or, in a root
// struct, the array of a container.
inline void TypeCheck::ValidateLinearField(TypeExpr *ft, const Field &f, string_view owner, Line l,
                                           bool root) {
    if (ft->kind == TY_ARRAY) {
        if (root) return;
        Error(l, cat("field ", f.name, " of ", owner, " is an array of linear-holding elements (",
                     TypeStr(ft), "), which only a root struct's field or a variable can be"));
    }
    if (root)
        Error(l, cat("field ", f.name, " of root ", owner, " holds a linear value (",
                     TypeStr(ft), "): only an array field of a root struct can hold linear "
                     "values (§5.5)"));
    if (LinearEmptyable(ft)) return;
    Error(l, cat("field ", f.name, " of ", owner, " has type ", TypeStr(ft), ", a linear value "
                 "with no empty state: a linear field is read with take(), which leaves it "
                 "empty, so declare it as an optional reference (linear T?) or a slice "
                 "(linear T[:])"));
}

inline void TypeCheck::ValidateType(TypeExpr *t, Line l, int pos) {
    if (t->lq) ValidateLinear(t, l, pos);
    switch (t->kind) {
        case TY_CONSTARG:
            Error(l, "an integer generic argument is a value, not a type");
        case TY_GENERIC:
            if (t->named->opaque) return;
            Error(l, cat("unknown type: ", t->named->name));
        case TY_UNRESOLVED:
            assert(false);
            return;
        case TY_INT: {
            // varint is encoded storage: it exists only inside compound
            // types (fields, elements) and behind references (§3.6).
            auto compound = pos == VT_FIELD || pos == VT_ELEM || pos == VT_POINTEE;
            if (t->intstorage == IS_VARINT && !compound)
                Error(l, "varint is a storage type: only fields and array elements");
            return;
        }
        case TY_FLT: return;
        case TY_BOOL: return;
        case TY_VOID:
            Error(l, "expression has no value here");
        case TY_FN:
            Error(l, "function value types are compile-time only and cannot be stored");
        case TY_STRUCT:
            // Check placement before instantiation: nested root ownership is
            // unsupported even if the nested type is empty, fixed-only,
            // generic, or the enclosing declaration is itself a root.
            if (t->struc->st->isroot && pos != VT_LOCAL && pos != VT_GLOBAL &&
                pos != VT_POINTEE)
                Error(l, cat("root struct ", TypeStr(t),
                             " can only be owned by a local or global variable; ",
                             pos == VT_PARAM ? "pass it by reference instead"
                             : pos == VT_RET ? "return a reference instead"
                             : "nested root owners are not supported"));
            GetStructInst(t);
            return;
        case TY_ENUM: {
            auto inst = GetEnumInst(t);
            if (!inst->validated && !t->enu->varmode)
                Error(l, cat("enum ", t->enu->en->name, " contains itself by value: a payload "
                             "holds one in variable mode (", t->enu->en->name, "..), as its "
                             "size varies (§3.4)"));
            if (inst->validated && !t->enu->varmode && !inst->allfixed)
                Error(l, cat("enum ", t->enu->en->name, " has non-fixed-size payloads and "
                             "can only be used in variable mode (",
                             t->enu->en->name, "..)"));
            // A fixed-mode payload is complete even if the group is still
            // collecting its field facts (EndRecursiveBuild).
            if (inst->validated && !t->enu->varmode &&
                (inst->pending ? HasRelRefT(t) : inst->selfrel))
                Error(l, cat("enum ", t->enu->en->name, " has payloads holding self-relative "
                             "references, which a copy does not keep (§3.9), and a fixed-mode ",
                             t->enu->en->name, " binds its payloads only by value (§3.5): use "
                             "it in variable mode (", t->enu->en->name, "..), whose payloads "
                             "bind by reference, or make the references `in pool`"));
            return;
        }
        case TY_VARIANT: {
            if (t->var->adt->kind != TY_ENUM)
                Error(l, cat("variant type of non-ADT type ", TypeStr(t->var->adt)));
            auto inst = GetEnumInst(t->var->adt);
            if (!inst->validated)
                BuildVariant(inst, (size_t)inst->en->VariantIndex(t->var->variant));
            break;
        }
        case TY_ARRAY: {
            RequireComplete(t, l);
            // What an array of any length holds bears on neither its size
            // class nor its layout, so its elements may be of a type still
            // being built (§3.4): they wait for it (EndRecursiveBuild).
            if (recursing.building && (t->arr->akind == A_VAR || t->arr->akind == A_GROW) &&
                MayRecurse(t->arr->sub)) {
                recursing.elems.push_back({ t, l, typechain });
                break;
            }
            ValidateType(t->arr->sub, l, VT_ELEM);
            NoFixedLinearElems(t, l);
            // One is the variable declaring it for its whole life, which
            // answers for its elements where its scope ends.
            if ((pos == VT_RET || pos == VT_PARAM) && HoldsLinear(t->arr->sub))
                Error(l, cat("an array of linear-holding elements (", TypeStr(t), ") is not ",
                             pos == VT_RET ? "returned" : "passed", " by value: declare it "
                             "where it lives, and pass a reference to it"));
            // All its slots are there whatever is in them.
            if (t->arr->akind == A_FIXED || t->arr->akind == A_LIMITED ||
                t->arr->akind == A_GROWSHRINK) {
                function<TypeExpr *(TypeExpr *)> open = [&](TypeExpr *x) -> TypeExpr * {
                    if (Unfinished(x)) return x;
                    if (x->kind == TY_ARRAY) return nullptr;
                    TypeExpr *found = nullptr;
                    AnyField(x, [&](TypeExpr *ft) { return (found = open(ft)) != nullptr; });
                    return found;
                };
                if (auto x = open(t->arr->sub))
                    Error(l, cat(x->kind == TY_STRUCT ? cat("struct ", x->struc->st->name)
                               : x->kind == TY_VARIANT ? cat("variant ", TypeStr(x))
                                                      : cat("enum ", x->enu->en->name),
                                 " contains itself by value: the slots of ", TypeStr(t),
                                 " are all there, whatever is in them; use ",
                                 TypeStr(t->arr->sub), "[] (§3.4)"));
            }
            auto ec = ClassOf(t->arr->sub);
            switch (t->arr->akind) {
                case A_FIXED:
                    ArraySize(t->arr);
                    if (ec != SC_FIXED)
                        Error(l, cat("fixed array elements must be fixed-size: ",
                                     TypeStr(t->arr->sub)));
                    break;
                case A_LIMITED:
                    if (t->arr->sizeexpr) ArraySize(t->arr);
                    if (ec != SC_FIXED)
                        Error(l, cat("limited array elements must be fixed-size: ",
                                     TypeStr(t->arr->sub)));
                    break;
                case A_GROWSHRINK:
                    if (ec != SC_FIXED)
                        Error(l, cat("grow-shrink array elements must be fixed-size: ",
                                     TypeStr(t->arr->sub)));
                    break;
                case A_VAR: case A_GROW:
                    if (ec == SC_RESIZABLE)
                        Error(l, cat("array elements may not be resizable: ",
                                     TypeStr(t->arr->sub)));
                    break;
            }
            break;
        }
        case TY_SLICE: case TY_REF:
            if (typesbuilding) laterpointees.push_back({ t, l, typechain });
            else ValidatePointee(t, l);
            return;
    }
    if (pos == VT_ELEM) NoZeroSizeElement(t, l);
}

// An element holding a linear value enters and leaves one at a time, by push
// and pop, which a fixed-length array has none of.
inline void TypeCheck::NoFixedLinearElems(TypeExpr *t, Line l) {
    if ((t->arr->akind == A_FIXED || t->arr->akind == A_VAR) && HoldsLinear(t->arr->sub))
        Error(l, cat("an array of fixed length cannot hold linear values (",
                     TypeStr(t->arr->sub), "): they enter and leave one at a time, by "
                     "push and pop, so use a growable array"));
}

inline void TypeCheck::ValidatePointee(TypeExpr *t, Line l) {
    if (t->kind == TY_SLICE) {
        ValidateType(t->sub, l, VT_ELEM);
        return;
    }
    // A pool's own type is only known once the globals are checked; the
    // driver revisits every concrete in-pool type then, and this catches the
    // ones substitution makes later.
    if (t->ref->pool && t->ref->pool->type && !HasGenerics(t->ref->sub)) ValidatePool(t);
    ValidateType(t->ref->sub, l, VT_POINTEE);
    if (t->ref->sub->lq)
        Error(l, cat("a reference to a linear value borrows it, as its plain type: write ",
                     TypeStr(ast.BorrowedOf(t->ref->sub)), "&, not (", TypeStr(t->ref->sub), ")&"));
    if (t->ref->lenstorage >= 0 && ClassOf(t->ref->sub) == SC_ROOT)
        Error(l, "root struct references must be plain references, not relative references");
}

// ------------------------------------------------------------------
// Small type constructors and views.

// A fresh `u8[>..]`: the text str() builds and the image to_bytes() writes
// (spec §3.7, §12). Fresh per call, since a result type
// is the call's own.
inline TypeExpr *TypeCheck::GrowU8Array(Line l) {
    return ast.ArrayOf(ast.inttypes[IS_U8], A_GROW, l);
}

// The value type a load from storage yields: numeric types load as
// themselves, varint decodes to i64 (§3.6), and relative references load
// as ordinary references (§3.9).
inline TypeExpr *TypeCheck::LoadType(TypeExpr *t) {
    if (t->kind == TY_INT && t->intstorage == IS_VARINT) return ast.inttypes[IS_I64];
    // A const value loads as a copy, which is plain; a const reference or
    // slice loads as itself, its qualifier being about the pointee.
    if (t->cq && !IsRefOrSlice(t)) return ast.PlainOf(t);
    if (IsRelRef(t)) {
        auto r = ast.RefTo(t->ref->sub, t->line, t->ref->optional);
        r->cq = t->cq;
        r->lq = t->lq;
        return r;
    }
    return t;
}

// Comparing a loaded type needs no persistent AST node. Keep these views on
// the stack, with exactly LoadType's conversion order, constness and source
// location. In particular a relative reference loses its storage/pool detail.
inline bool TypeCheck::LoadedTypeEq(TypeExpr *t, TypeExpr *of) {
    if (t->kind == TY_INT && t->intstorage == IS_VARINT)
        return TypeEq(ast.inttypes[IS_I64], of);
    TypeExpr value = *t;
    if (t->cq && !IsRefOrSlice(t)) {
        value.cq = false;
        return TypeEq(&value, of);
    }
    if (IsRelRef(t)) {
        TypeRef ref;
        ref.sub = t->ref->sub;
        ref.optional = t->ref->optional;
        value.ref = &ref;
        return TypeEq(&value, of);
    }
    return TypeEq(t, of);
}

// The type a value that a type argument gives type t has: a function result
// or a default<T>(). A relative reference is only ever storage, so as a
// value it is the plain reference a load of it gives (§3.9).
inline TypeExpr *TypeCheck::ValueType(TypeExpr *t) {
    return IsRelRef(t) ? LoadType(t) : t;
}

// The type of a variable or parameter declared with written type t, which
// is s in the current bindings. A variable or parameter is a relative slot
// only where its declaration spells the relative reference (or names an
// alias of one): one a type argument makes relative, a `T` or `T?` local in
// generic code over an array of links, holds the plain reference, as a
// result of that type does (§3.9).
inline TypeExpr *TypeCheck::DeclType(TypeExpr *t, TypeExpr *s) {
    return IsRelRef(t) ? s : ValueType(s);
}

// The implicit numeric widenings (§6.3): conversions that can never
// change a value — to a wider type of the same signedness, or from an
// unsigned type to any strictly wider signed type; f32 to f64.
inline bool TypeCheck::ImplicitInt(IntStorage from, IntStorage to) {
    if (from == IS_VARINT || to == IS_VARINT) return false;
    if (from == to) return true;
    if (IntBits(from) >= IntBits(to)) return false;
    return IsUnsigned(to) ? IsUnsigned(from) : true;
}

// Positions that accept any integer type (indices, slice bounds, sizes,
// counts): the value is used at 64 bits internally; a u64 above i64.max
// is out of range for every such use and the bounds check catches it.
inline Val TypeCheck::CheckIntAny(Node *n) {
    auto v = Operand(n);
    if (!IsIntT(v.type))
        Error(n, cat("an integer is expected here, got ", TypeStr(v.type)));
    return v;
}

// Does this type embed self-relative references at the value level (not
// behind plain references/slices)? Those are the offsets that depend on
// where the value sits, so a copy would carry the wrong ones; an
// `in pool` offset is measured from the pool and copies fine (§3.9), and
// counts only with `inpool`.
inline bool TypeCheck::HasRelRefT(TypeExpr *t, bool inpool) {
    return HasRelRefOf(t, inpool, [&](TypeExpr *x) { return FieldRuns(x); });
}

// Whether n constructs its result with valid self-relative links for this use.
// A temporary read uses the result's own storage. A copy destination can
// require another representation. `result` selects a multi-value call's result,
// and `dest` is the type of the destination a copy goes to, where known.
inline bool TypeCheck::BuiltWhereReceived(Node *n, size_t result, RelRefUse use,
                                          TypeExpr *dest) {
    if (!n || (n->exprtype && n->exprtype->kind == TY_VOID)) return true;
    auto built = [&](Node *branch) { return BuiltWhereReceived(branch, result, use, dest); };
    if (auto b = Is<Block>(n)) return built(b->tail);
    if (auto x = Is<IfExpr>(n)) return built(x->thenb) && built(x->elseb);
    if (auto m = Is<MatchExpr>(n))
        return all_of(m->arms.begin(), m->arms.end(), [&](const MatchArm &a) {
            return built(a.body);
        });
    auto breaks = [&](const vector<Break *> &bs) {
        return all_of(bs.begin(), bs.end(), [&](Break *b) { return built(b->val); });
    };
    if (auto l = Is<LoopExpr>(n)) return breaks(l->breaks);
    if (auto b = Is<EarlyBlock>(n))
        return breaks(b->breaks) && built(b->body->tail);
    if (Is<StructLit>(n) || Is<ArrayLit>(n)) return true;   // Constructed in place.
    if (auto d = Is<Dot>(n); d && d->variantconst) return true;   // A payload-less variant: a tag.
    auto c = Is<Call>(n);
    if (!c) return false;
    // A default value's relative references are nulls, an empty limited
    // array's none, and `self` where a field's default says so: offsets that
    // mean the same wherever the value sits.
    if (c->builtin == B_DEFAULT) return true;
    // from_bytes verifies links within its first result's own element region (§12).
    // A read uses that region directly, and so does a destination of the
    // result's own type, which the region is built in. Another kind or layout
    // of destination receives a copy.
    if (c->builtin == B_FROM_BYTES)
        return result == 0 && (use == RRU_TEMP_READ ||
                               (dest && !c->rettypes.empty() && TypeEq(dest, c->rettypes[0])));
    // The inline body's tail is checked as a value before the call can
    // expose it as fresh; returning existing relative storage is a copy.
    if (c->fvbody && result == 0) return built(c->fvbody->tail);
    // A function's fresh relative aggregate is built at its receiver
    // (§4.3, §7.3); its returns obey this same rule and any links into the
    // receiving root are validated at each call (CheckCalleeRelative).
    // A reference result is none of these: what it points at is copied, out
    // of the storage its links point within.
    if (c->builtin < 0 && result < c->rettypes.size() && !IsRefOrSlice(c->rettypes[result])) {
        auto user = [](FnSpec *s) { return s && s->sf && !s->sf->isextern; };
        auto &ds = c->dispatch;
        return ds.empty() ? user(c->spec) : all_of(ds.begin(), ds.end(), user);
    }
    return false;
}

// A copy of a value containing self-relative references would carry
// offsets measured from the source location; only in-place construction
// (a literal) is allowed for now. TODO: track the region a relative
// reference ranges over so whole-region copies can be permitted.
// `result`: which of a multi-value call's results n gives. `bind`: the
// un-annotated declaration n initializes, and `src` the value it gives.
inline void TypeCheck::NoRelRefCopy(Node *n, TypeExpr *t, size_t result, const VarDecl *bind,
                                    const Val *src) {
    if (!reachable || !t) return;
    if (IsRefOrSlice(t) || !HasRelRefT(t)) return;
    if (BuiltWhereReceived(n, result, RRU_COPY, t)) return;
    if (auto id = Is<Ident>(n); id && n == retvalnode && AllowNamedResult(id, t)) return;
    auto msg = cat("copying a value of type ", TypeStr(t), ", which contains self-relative "
                   "references, is not supported; construct it in place");
    // A declaration copying storage or what a reference points at most
    // likely meant to bind it (§3.8).
    auto c = Is<Call>(n);
    auto refcall = c && result < c->rettypes.size() && IsPlainRef(c->rettypes[result]);
    auto path = Is<Ident>(n) || Is<Dot>(n) || Is<Index>(n);
    if (bind && src && ((path && (src->lvalue || src->pointee)) || refcall)) {
        string names;
        for (size_t i = 0; i < bind->names.size(); i++)
            if (bind->inits.size() == 1 || bind->inits[i] == n)
                names += cat(names.empty() ? "" : ", ", bind->names[i]);
        msg += cat(", or bind a reference to it with .=: ", bind->isvar ? "var " : "let ", names,
                   " .= ", ExprStr(n));
    }
    Error(n, msg);
}

// A part of type `member` read, viewed or rendered out of the temporary a
// value of type t is materialized in (TempContents), which may hold a copy:
// a self-relative reference read out of a copy would measure from the copy.
// A path's own value lies in storage, or in a temporary whose read its own
// base checked.
inline void TypeCheck::NoRelRefTempRead(Node *base, TypeExpr *t, TypeExpr *member) {
    if (!reachable || Is<Ident>(base) || Is<Dot>(base) || Is<Index>(base)) return;
    if (!HasRelRefT(member) || BuiltWhereReceived(base, 0, RRU_TEMP_READ)) return;
    Error(base, cat("copying a value of type ", TypeStr(t), ", which contains self-relative "
                    "references, is not supported: its links, read out of this copy, would be "
                    "measured from the copy; read them where the value is stored"));
}

// `return x` of a local every return of the function gives is built at the
// result's destination from its declaration (§7.3), so nothing is copied:
// the local is declared at the top of the body, the result is not
// fixed-size, and its layout is the local's, or a resizable array's elements
// make the variable array returned. Whether every return gives it only the
// whole body says, which the end of its check judges (CheckNamedResultUses).
inline bool TypeCheck::AllowNamedResult(Ident *id, TypeExpr *t) {
    auto &fr = frames.back();
    auto spec = fr.spec;
    auto vd = id->vdef;
    // A result type still to be inferred is the type of this single value.
    if (!spec || !fr.sf || fr.isfunval || fr.isdefault || !spec->body || !vd || !vd->type ||
        (spec->retsknown && spec->rets.size() != 1) || ClassOf(t) == SC_FIXED)
        return false;
    auto top = false;
    for (auto st : spec->body->stmts)
        if (auto d = Is<VarDecl>(st); d && d->defs.size() == 1 && d->defs[0] == vd) top = true;
    if (!top) return false;
    auto ct = vd->type;
    auto elems = IsArrayKind(ct, A_GROW) || IsArrayKind(ct, A_GROWSHRINK);
    if (!TypeEq(ct, t) && !(elems && IsArrayKind(t, A_VAR) && TypeEq(ct->arr->sub, t->arr->sub)))
        return false;
    if (!NamedResultKeepsLinks(ct)) return false;
    namedresultuses.push_back({ spec, id, vd });
    return true;
}

// The named result a body's returns agree on, as codegen finds it on the
// final body (CodeGen::NamedResult): a local declared alone at the top of
// the body that every return of the function gives, the tail included. A
// return not checked as one of this function's counts as one.
inline VarDef *TypeCheck::NamedResultOf(FnSpec *spec) {
    return const_cast<VarDef *>(goose::NamedResultOf(spec->body, spec->sf, 1, 0, nullptr, true));
}

// The returns that relied on being the body's named result (AllowNamedResult)
// stand where the body has one and it is theirs.
inline void TypeCheck::CheckNamedResultUses(FnSpec *spec) {
    VarDef *named = nullptr;
    auto found = false;
    for (size_t i = 0; i < namedresultuses.size();) {
        auto u = namedresultuses[i];
        if (u.spec != spec) {
            i++;
            continue;
        }
        namedresultuses.erase(namedresultuses.begin() + (ptrdiff_t)i);
        if (!found) {
            named = NamedResultOf(spec);
            found = true;
        }
        if (named != u.var)
            Error(u.at, cat("copying a value of type ", TypeStr(u.var->type), ", which contains "
                            "self-relative references, is not supported: ", u.var->name,
                            " is built where the result goes only where every return of ",
                            spec->sf->name, " gives it (§7.3); construct it in place"));
        spec->relnamedresult = true;
    }
}

// The pointee types of the self-relative references a value of type t holds
// by value.
inline void TypeCheck::SelfRelPointees(TypeExpr *t, vector<TypeExpr *> &out) {
    switch (t->kind) {
        case TY_REF:
            if (IsSelfRelRef(t)) out.push_back(LoadType(t->ref->sub));
            return;
        case TY_ARRAY: SelfRelPointees(t->arr->sub, out); return;
        default: EachField(t, [&](TypeExpr *ft) { SelfRelPointees(ft, out); });
    }
}

// A resizable struct returned as a named result keeps its resizable tail at
// the destination, but its fields before the tail reach the caller's header
// as a copy (C.3): a self-relative reference among them, or one in the tail
// to a value they hold, would still measure from where they were.
inline bool TypeCheck::NamedResultKeepsLinks(TypeExpr *t) {
    vector<TypeExpr *> head;
    auto tail = t;
    while (tail->kind == TY_STRUCT && ClassOf(tail) == SC_RESIZABLE) {
        vector<TypeExpr *> fts;
        EachField(tail, [&](TypeExpr *ft) { fts.push_back(ft); });
        if (fts.empty()) break;
        head.insert(head.end(), fts.begin(), fts.end() - 1);
        tail = fts.back();
    }
    if (tail->kind != TY_ARRAY && ClassOf(tail) == SC_RESIZABLE) return false;
    vector<TypeExpr *> pointees;
    SelfRelPointees(tail, pointees);
    for (auto h : head) {
        if (HasRelRefT(h)) return false;
        for (auto p : pointees)
            if (CanContain(h, p)) return false;
    }
    return true;
}

// ------------------------------------------------------------------
// Pool-relative references (§3.9). `T&<u32 in pool>` names a global pool
// at the declaration, so nothing has to be discovered per call site: the
// base is that global's, everywhere.

// Names resolve once, before any type is instantiated, so the pool is
// part of the type's identity from the first comparison on.
inline VarDef *TypeCheck::NamedArrayComponent(VarDef *global, string_view name, Line line) {
    auto dot = name.find('.');
    if (dot == string_view::npos) return global;
    auto field = name.substr(dot + 1);
    if (field.find('.') != string_view::npos)
        Error(line, cat("in ", name, ": a named array component must be a direct field of a "
                        "global root owner"));
    auto &c = namedcomponents[{ global, field }];
    if (!c) {
        c = ast.NewVarDef();
        c->name = ast.Intern(cat(global->name, ".", field));
        c->line = line;
        c->isglobal = true;
        c->isvar = global->isvar;
        c->componentowner = global;
    }
    return c;
}

inline void TypeCheck::ValidateNamedComponents() {
    for (auto &[key, c] : namedcomponents) {
        auto [owner, field] = key;
        auto t = owner->type;
        if (!t || t->kind != TY_STRUCT || !t->struc->st->isroot)
            Error(c->line, cat("in ", c->name, ": a named array component must be a direct "
                               "field of a global root owner"));
        if (c->componentfield < 0)
            Error(c->line, cat("in ", c->name, ": root struct ", t->struc->st->name,
                               " has no field ", field));
        if (t->cq || t->struc->st->fields[c->componentfield].isconst || c->type->cq)
            Error(c->line, cat("in ", c->name, ": a named array component must be mutable"));
    }
}

inline void TypeCheck::ResolvePools() {
    for (auto t : ast.alltypes) {
        if (t->kind != TY_REF || t->ref->poolname.empty()) continue;
        auto name = t->ref->poolname;
        auto g = ast.LookupGlobal(name.substr(0, name.find('.')), t->ref->poolns);
        if (!g || g->defs.empty())
            Error(t->line, cat("in ", t->ref->poolname,
                               ": a relative reference's pool must be a global variable; a "
                               "local or parameter pool has no name at this declaration, so "
                               "use the self-relative form ", TypeStr(t->ref->sub), "&<",
                               IntStorageName(t->ref->lenstorage), "> instead (§3.9)"));
        t->ref->pool = NamedArrayComponent(g->defs[0], name, t->line);
        poolglobals.insert(t->ref->pool);
        if (t->ref->pool->componentowner) poolowners.insert(t->ref->pool->componentowner);
    }
}

// Index and bound types name a global array the same way (§3.11), resolved
// once so that the array is part of the type's identity from the first
// comparison on. Copies of a type share the detail, so each resolves once.
inline void TypeCheck::ResolveIndexTypes() {
    for (auto t : ast.alltypes) {
        if (t->kind != TY_INT || !t->ix || t->ix->arr) continue;
        auto name = t->ix->name;
        auto g = ast.LookupGlobal(name.substr(0, name.find('.')), t->ix->ns);
        if (!g || g->defs.empty())
            Error(t->line, cat("in ", t->ix->name, ": the array of an index type must be a "
                               "global variable; a local or parameter has no name where a "
                               "type is declared (§3.11)"));
        t->ix->arr = NamedArrayComponent(g->defs[0], name, t->line);
        indexarrays.insert(t->ix->arr);
    }
}

// The array must never shrink, which a grow-only global var or a fixed-size
// global array promises (§3.11, §5.1), and must be indexable: fixed-size
// elements.
inline void TypeCheck::ValidateIndexType(TypeExpr *t) {
    auto a = t->ix->arr;
    auto at = a->type;
    auto fixed = at && IsArrayKind(at, A_FIXED);
    auto grow = at && IsArrayKind(at, A_GROW) && a->isvar;
    if (!fixed && !grow)
        Error(t->line, cat("in ", a->name, ": the array of an index type must be a grow-only "
                           "resizable global var (", a->name, ": T[>..]) or a fixed-size global "
                           "array (", a->name, ": T[N]), not ",
                           at ? TypeStr(at) : string("an unresolved type"),
                           ", since the type relies on its length never going down (§3.11)"));
    if (ClassOf(at->arr->sub) != SC_FIXED)
        Error(t->line, cat("in ", a->name, ": ", TypeStr(at), " holds variable-size elements, "
                           "which cannot be indexed, so nothing can be an index of it (§3.11)"));
    if (!t->ix->opt) return;
    // The width's highest value is the null, so no index may have it. A
    // grow-only array holds as many elements as its stack's reservation has
    // room for, which u32 is checked against where the C is compiled
    // (CodeGen::EmitIndexOptLimits).
    auto null = IndexNull(t->intstorage);
    if (fixed && (uint64_t)ArraySize(at->arr) > null)
        Error(t->line, cat(TypeStr(t), " has no value left for null: ", a->name, " has ",
                           ArraySize(at->arr), " elements, and ", IntStorageName(t->intstorage),
                           " names ", null, " beside it (§3.11)"));
    if (grow && IntBits(t->intstorage) < 32)
        Error(t->line, cat(TypeStr(t), " cannot name every element ", a->name, " may grow to "
                           "and null: an optional index of a grow-only array is a u32 or a u64 "
                           "(§3.11)"));
}

// The named pool or owner a reference rooted at `r` points into, or null.
// A parameter class retains the identity shared by its call sites. Projecting
// an owner class selects that same global owner's component.
inline VarDef *TypeCheck::PoolOf(VarDef *r) {
    if (!r) return nullptr;
    if (r->isglobal) return poolglobals.count(r) || poolowners.count(r) ? r : nullptr;
    if (r->classpool) return r->classpool;
    if (r->componentowner) {
        auto owner = PoolOf(r->componentowner);
        if (owner && owner->type && TypeEq(owner->type, r->componentbase)) {
            auto c = owner->components[r->componentfield];
            return poolglobals.count(c) ? c : nullptr;
        }
    }
    return nullptr;
}

// The pool must be storage a `T` can live in, and one whose base never
// moves: a grow-only resizable global grows by bumping its stack's top.
inline void TypeCheck::ValidatePool(TypeExpr *t) {
    auto pool = t->ref->pool;
    auto pt = pool->type;
    if (!pt || !IsArrayKind(pt, A_GROW))
        Error(t->line, cat("in ", pool->name, ": a relative reference's pool must be a "
                           "grow-only resizable global (", pool->name, ": T[>..]), not ",
                           pt ? TypeStr(pt) : string("an unresolved type"), " (§3.9)"));
    if (!pool->isvar)
        ErrorIn(LocOf(t->line), cat("in ", pool->name, ": a relative reference's pool must be a "
                                    "var (§3.9)"), Chain(ActiveExpansionTrace()),
                { (pool->componentowner ? pool->componentowner : pool)->name, false });
    if (!CanContain(pt, t->ref->sub))
        Error(t->line, cat("in ", pool->name, ": ", TypeStr(pool->type),
                           " cannot hold a value of type ", TypeStr(t->ref->sub),
                           ", so nothing in it can be pointed at (§3.9)"));
}

// ------------------------------------------------------------------
// Read-back roots (§9.5): what a reference or slice loaded out of a
// container points into.
//
// The container names a scope the pointee outlives, not the storage that
// owns it, so the checker re-derives the owner from the one thing it does
// know about that scope: which variables in it can hold the pointee type
// by value. A variable that only holds *references* to it cannot be its
// owner. Where exactly one such candidate exists the read-back is that
// variable, and rules that need identity (a relative-reference store,
// §3.9) may use it; otherwise the candidates only bound the lifetime.

// A question about two types answered once where both graphs are complete,
// as AppendArrayElemsReached's is; an unfinished graph takes the walk each
// time. A complete graph stays complete, so a pair once answered needs no
// second look at its graphs.
template<typename F> bool TypeCheck::StableTypeQuery(TypePairCache &cache, TypeExpr *t,
                                                     TypeExpr *of, F walk) {
    pair key { t, of };
    if (auto known = cache.find(key)) {
        // Assertion builds compare each cached answer with the walk.
        assert(recursivewalks.open || *known == walk());
        return *known;
    }
    if (typesbuilding || recursivewalks.open || !stabletypes.Ready(t) || !stabletypes.Ready(of))
        return walk();
    auto r = walk();
    cache[key] = r;
    return r;
}

// Can a value of type `t` contain an `of` by value anywhere inside it? A
// reference or slice field ends the search: what is behind one belongs to
// its own root. A slice's pointee is its element type as stored, which for a
// relative reference is not the plain reference a load yields, so the stored
// type matches too. Only the types holding others are worth remembering an
// answer for.
inline bool TypeCheck::CanContain(TypeExpr *t, TypeExpr *of) {
    if (!t) return false;
    switch (t->kind) {
        case TY_STRUCT: case TY_ENUM: case TY_VARIANT: case TY_ARRAY:
            return StableTypeQuery(cancontain, t, of, [&]() { return CanContainWalk(t, of); });
        default: return CanContainWalk(t, of);
    }
}

inline bool TypeCheck::CanContainWalk(TypeExpr *t, TypeExpr *of) {
    if (TypeEq(t, of)) return true;
    auto loaded = LoadedTypeEq(t, of);
    assert(loaded == TypeEq(LoadType(t), of));
    if (loaded) return true;
    // A root's component variables enumerate their own regions; the owner
    // itself names only the control record, never all their storage at once.
    if (t->kind == TY_STRUCT && t->struc->st->isroot) return false;
    // A frame is fixed-size (§7.16), so no array that grows and
    // no root is part of it. Its fields are asked only for what they could
    // hold: asking lays the frame out, and that may be from inside the check
    // of a coroutine its own body calls.
    if (t->kind == TY_STRUCT && t->struc->st->coro && ClassOf(of) != SC_FIXED) return false;
    if (t->kind == TY_ARRAY) return CanContain(t->arr->sub, of);
    return AnyField(t, [&](TypeExpr *ft) { return CanContain(ft, of); });
}

// CanContain up to qualifiers and storage forms: false only where no part
// of t by value may be an `of` (MaySameType), so a `const` pointee or a
// loaded field type never makes two such types miss.
inline bool TypeCheck::MayHoldValueOf(TypeExpr *t, TypeExpr *of) {
    if (MaySameType(t, of)) return true;
    if (t->kind == TY_ARRAY) return MayHoldValueOf(t->arr->sub, of);
    return AnyField(t, [&](TypeExpr *ft) { return MayHoldValueOf(ft, of); });
}

// Whether a value of type t holds a self-relative link by value, at any
// depth, whose pointee may lie in a value of type `in`: one of them, a part
// of one, or a byte of one, which a bytes_of view links to (§3.9). Parts of
// type `skip` are left out.
inline bool TypeCheck::LinksInto(TypeExpr *t, TypeExpr *in, TypeExpr *skip) {
    if (skip && TopConstEq(t, skip)) return false;
    switch (t->kind) {
        case TY_REF:
            return IsSelfRelRef(t) && (IsU8(t->ref->sub) || MayHoldValueOf(in, t->ref->sub));
        case TY_ARRAY: return LinksInto(t->arr->sub, in, skip);
        default: return AnyField(t, [&](TypeExpr *ft) { return LinksInto(ft, in, skip); });
    }
}

// A limited array's live elements may link to its slots past the length
// (§5.3), which a value keeping only the live elements drops: such a link
// would then name whatever lies past the received value. Received as
// anything but its own type -- a `T[]`, a `T[>..]`, a limited array of
// another capacity -- its elements may hold no link into the array at all,
// since which slots a link names is not tracked.
inline void TypeCheck::NoLimitedLinkDrop(Node *n, TypeExpr *from, TypeExpr *to) {
    if (!reachable || !from || !to || !IsArrayKind(from, A_LIMITED) || to->kind != TY_ARRAY ||
        TopConstEq(from, to))
        return;
    auto elem = from->arr->sub;
    if (!LinksInto(elem, elem)) return;
    Error(n, cat("receiving a value of type ", TypeStr(from), " as ", TypeStr(to),
                 " keeps only its live elements, while an element may hold a self-relative "
                 "link to a slot past its length (§5.3); receive it as a limited array"));
}

// Whether a and b may be one type up to qualifiers and storage forms: of
// one kind, the same struct or enum, integers of one width (a varint loads
// as any), floats of one width, arrays of one kind of such elements.
inline bool TypeCheck::MaySameType(TypeExpr *a, TypeExpr *b) {
    auto adt = [](TypeExpr *x) { return x->kind == TY_ENUM || x->kind == TY_VARIANT; };
    if (adt(a) || adt(b))
        return adt(a) && adt(b) &&
               (a->kind != TY_ENUM || b->kind != TY_ENUM || a->enu->en == b->enu->en);
    if (a->kind != b->kind) return false;
    switch (a->kind) {
        case TY_STRUCT: return a->struc->st == b->struc->st;
        case TY_INT:
            return a->intstorage == b->intstorage || a->intstorage == IS_VARINT ||
                   b->intstorage == IS_VARINT;
        case TY_FLT: return a->fltstorage == b->fltstorage;
        case TY_ARRAY:
            return a->arr->akind == b->arr->akind && MaySameType(a->arr->sub, b->arr->sub);
        default: return true;
    }
}

// The pointee type a reference or slice type reaches: for a slice, its
// elements (a candidate must hold a run of those).
inline TypeExpr *TypeCheck::PointeeOf(TypeExpr *t) {
    if (t->kind == TY_REF) return LoadType(t->ref->sub);
    if (t->kind == TY_SLICE) return t->sub;
    return nullptr;
}

// The variables of frame fi and of the frames up its lexical chain,
// innermost first: each frame's, as many as are declared by now (or by the
// defer DeferShrinksLeaving judges, scanvarsend), then those
// of its lexical parent, or for a default's frame those of the code running
// it, the frame below. A frame `seen` marks ends the walk, and each frame
// walked is marked.
inline void TypeCheck::LexicalVars(int fi, vector<bool> *seen,
                                   const function<void(VarDef *)> &f) {
    while (fi >= 0 && !(seen && (*seen)[fi])) {
        if (seen) (*seen)[fi] = true;
        auto &fr = frames[fi];
        auto limit = fi == (int)frames.size() - 1 ? (int)vars.size()
                                                  : frames[fi + 1].varbase;
        for (auto i = std::min(limit, scanvarsend) - 1; i >= fr.varbase; i--) f(vars[i]);
        fi = fr.isdefault ? fi - 1 : fr.lexframe;
    }
}

// Every variable in scope in the body being checked and in its lexical
// parents at the call (§7.5): all LookupVar reaches that is still in scope,
// and for a nested function also what its declaration does not see, since a
// reference handed to the body may point there (a later nested function's
// result, a function value written at the call). Globals are enumerated
// separately.
inline void TypeCheck::VisibleVars(const function<void(VarDef *)> &f) {
    LexicalVars((int)frames.size() - 1, nullptr, f);
}

// The variables a shrink at the point being checked may leave pointing into
// freed storage: those VisibleVars gives, and inside a function value's body
// those of the function running it, which the body cannot name but runs in
// the middle of (§7.6), with that function's lexical parents in turn.
inline void TypeCheck::ShrinkScanVars(const function<void(VarDef *)> &f) {
    vector<bool> seen(frames.size(), false);
    for (auto fi = (int)frames.size() - 1; fi >= 0; fi--) {
        LexicalVars(fi, &seen, f);
        auto nf = NamedFrames(fi, frames[fi].spec);
        for (auto i = (int)nf.size() - 1; i >= 0; i--) LexicalVars(nf[i], &seen, f);
        if (!frames[fi].isfunval) break;
    }
}

// A string literal is a run of u8s, so static data owns anything a
// literal could supply.
inline bool TypeCheck::StaticCanContain(TypeExpr *of) {
    return of->kind == TY_INT && of->intstorage == IS_U8;
}

// The types of the storage a value of type t leads to through the plain
// references and slices it holds, at any remove, each once. Into an empty
// `out`, a complete graph's answer is the one it gave before, as
// StableTypeQuery's are (a complete graph stays complete); into a non-empty
// one the walk stops at the types already there, so it is taken each time.
inline void TypeCheck::ReachedThroughRefs(TypeExpr *t, vector<TypeExpr *> &out) {
    if (out.empty()) {
        if (auto it = reachedthrough.find(t); it != reachedthrough.end()) {
            out = it->second;
#ifndef NDEBUG
            // Assertion builds compare each cached answer with the walk, up
            // to TypeEq: a pointee loads into a fresh node (LoadType).
            vector<TypeExpr *> walked;
            ReachedThroughRefsWalk(t, walked);
            assert(TypeArgsEq(walked, out));
#endif
            return;
        }
        if (!typesbuilding && stabletypes.Ready(t)) {
            ReachedThroughRefsWalk(t, out);
            reachedthrough[t] = out;
            return;
        }
    }
    ReachedThroughRefsWalk(t, out);
}

inline void TypeCheck::ReachedThroughRefsWalk(TypeExpr *t, vector<TypeExpr *> &out) {
    vector<TypeExpr *> work;
    RefPointees(t, work);
    while (!work.empty()) {
        auto p = work.back();
        work.pop_back();
        auto again = false;
        for (auto s : out) again = again || TypeEq(s, p);
        if (again) continue;
        out.push_back(p);
        RefPointees(p, work);
    }
}

// Whether storage that can hold an `of` is among those.
inline bool TypeCheck::ReachesThroughRefs(TypeExpr *t, TypeExpr *of) {
    return StableTypeQuery(reachesthrough, t, of, [&]() {
        vector<TypeExpr *> reached;
        ReachedThroughRefs(t, reached);
        for (auto p : reached)
            if (CanContain(p, of)) return true;
        return false;
    });
}

// The types of the storage an inexact root r stands for beside its own: a
// bound names a scope, and what it bounds may lie anywhere r's references
// lead (a read-back out of a container, the contents a holder copied out
// of one, a result a callee read out of its parameter). A parameter's class
// has no type of its own; what its parameters' types lead to is recorded
// on it (VarDef::classreach).
inline void TypeCheck::BoundReach(VarDef *r, vector<TypeExpr *> &out) {
    if (!r) return;
    if (r->type) ReachedThroughRefs(r->type, out);
    else out.insert(out.end(), r->classreach.begin(), r->classreach.end());
}

// The candidates for a pointee of type `of`, each an alternative of where it
// may point (§9.5): every global whose own storage can hold one, exactly;
// static data where a literal could supply one; and, unless `globalsonly`,
// every named local at scope depth `d` or shallower that can hold one,
// exactly, and the roots of the references and slices in scope whose
// pointees can (a parameter's caller-side storage is reachable only through
// it), as those references have them. Where the pointee is the slot a
// reference names (`slots`), a slice variable's own storage holds a slice
// (§3.8): a local's once a reference to it has been made (VarDef::slotref),
// before which nothing can hold one, a global's always, since a function
// checked later may make one. The references a parameter holds by value or
// points at lead on into more of the caller's storage, which this function
// cannot enumerate: everything stored there outlives the parameter's root,
// so that root stands in for it, as a bound.
inline Roots TypeCheck::RootCandidates(TypeExpr *of, int d, bool globalsonly, bool writable,
                                       bool slots) {
    Roots out;
    auto beyond = [&](VarDef *v, TypeExpr *t, int rd) {
        if (!v->isparam || !v->refrootknown || !ReachesThroughRefs(t, of)) return;
        for (auto &a : v->ref.alts)
            if (Depth(a.root) <= rd) out.Add({ a.root, false });
    };
    auto consider = [&](VarDef *v, int rd) {
        if (!v->type) return;
        if (IsRefOrSlice(v->type)) {
            if (!v->refrootknown) return;   // No commitment yet; nothing stored from it.
            if (slots && SliceVarOf(v) && (v->slotref || v->isglobal) && Depth(v) <= rd &&
                CanContain(v->type, of))
                out.Add({ v, true });
            auto pt = PointeeOf(v->type);
            if (!pt) return;
            if (CanContain(pt, of))
                for (auto &a : v->ref.alts)
                    if (Depth(a.root) <= rd) out.Add({ a.root, a.exact, a.from });
            beyond(v, pt, rd);
        } else {
            if (Depth(v) <= rd && CanContain(v->type, of)) out.Add({ v, true });
            // A holder parameter's contents: its class root (CheckSpecBody).
            beyond(v, v->type, rd);
        }
    };
    if (!globalsonly) VisibleVars([&](VarDef *v) { if (!v->isglobal) consider(v, d); });
    auto unchecked = false;
    auto global = [&](VarDecl *g, VarDef *gd) {
        consider(gd, 0);
        for (auto c : gd->components) if (c) consider(c, 0);
        unchecked = unchecked || (!gd->type && !(g->type && IsRefOrSlice(g->type)));
    };
    auto settled = globalsdone && !typesbuilding && stabletypes.Ready(of);
    auto known = settled ? globalcands.find(of) : nullptr;
    if (known) {
        for (auto [g, gd] : *known) global(g, gd);
    } else {
        vector<pair<VarDecl *, VarDef *>> cands;
        for (auto g : ast.globals)
            for (auto gd : g->defs) {
                global(g, gd);
                if (settled && (!stabletypes.Ready(gd->type) || IsRefOrSlice(gd->type) ||
                                ClassOf(gd->type) == SC_ROOT || CanContain(gd->type, of)))
                    cands.push_back({ g, gd });
            }
        if (settled) globalcands[of] = std::move(cands);
    }
    // A writable reference or slice is never given static data but a null or an
    // empty slice (§9.5: literals only go into const slots), which point at no
    // storage, so static data does not stand beside a real candidate for one.
    auto hasstatic = out.Has(nullptr) || StaticCanContain(of);
    out.alts.erase(std::remove_if(out.alts.begin(), out.alts.end(),
                                  [](const RootAlt &a) { return !a.root; }),
                   out.alts.end());
    if (writable && !out.None()) hasstatic = false;
    if (hasstatic) out.Add({ nullptr, true });
    // A function's body checked for a global initializer's call runs before
    // the later globals exist, but its check serves the calls after them
    // too, when any of them may hold one: a global whose declaration is not
    // checked yet has no type to ask, so the globals are a bound there (as a
    // global holder's contents are).
    if (unchecked && CurRealFrame().spec) out.Add({ nullptr, false });
    return out;
}

// Whether v is a value in a temporary of its own (a literal, a call result,
// a copy, TempCopy), and if so where a reference or slice loaded out of it
// points: not into the temporary, since a literal's initializers, a
// callee's result or the copy's source supplied everything it holds, but
// where they point, its holder root (§9.2).
inline bool TypeCheck::TempContents(const Val &v, ReadBack &contents) {
    if (!IsTemp(v.Root()) || IsRefOrSlice(v.type)) return false;
    contents.roots = ContentsOf(v);
    contents.from = v.holderfrom;
    return true;
}

// Where a reference/slice of type `rt` loaded out of a container rooted at
// `container` points; a temporary's `contents` are its holder root.
// `slotread`: it was loaded out of a field, an element or a global
// (RootAlt::slotread).
inline Roots TypeCheck::ReadBackRoot(TypeExpr *rt, const Roots &container, bool byteview,
                                     const ReadBack *contents, bool slotread, bool inplace) {
    Roots out;
    // A container that points nowhere yet (Roots::unknown): neither do its
    // contents.
    if (container.Unknown()) {
        out.unknown = true;
        return out;
    }
    auto relative = IsRelRef(rt);
    if (contents && !relative && container.Any([&](const RootAlt &a) { return IsTemp(a.root); }))
        return contents->roots;
    // A relative reference that names a pool points into that pool, exactly,
    // wherever the container sits (§3.9).
    if (relative && rt->ref->pool) {
        out.Set(rt->ref->pool, true);
        return out;
    }
    auto of = PointeeOf(rt);
    for (auto &c : container.alts) {
        auto croot = c.root;
        // The container the value is read out of, whose stores say what it
        // holds: a root that only bounds the container is none. Out of the
        // storage a parameter's class stands for, the value is one of the
        // views that storage holds (RootAlt::classread).
        auto from = c.exact ? croot : nullptr;
        auto classread = from && IsClassRoot(croot);
        // A variable of a function around the body, whose stores say what it
        // holds: read by this as by its name.
        if (croot && croot->type && OuterLocal(croot)) NoteEnvRead(croot);
        // A holder whose contents point nowhere yet (Roots::unknown).
        if (croot && !croot->isglobal && croot->contents.Unknown()) {
            out.unknown = true;
            continue;
        }
        // For read-only bytes in a global holder the store record says
        // which arrays they can view. Keep that source even for ordinary
        // slices, which need no byte-view mark for alias checks.
        if (byteview || (croot && croot->isglobal && !IsBoundVar(croot) && HasByteSlot(rt))) {
            // A byte view can point at any typed storage: the container's
            // contents where they are known, else the container as a bound.
            if (from && !croot->isglobal && !croot->contents.None()) {
                for (auto &a : croot->contents.alts) out.Add({ a.root, false, from });
            } else {
                out.Add({ croot, false, from, false, classread });
            }
            continue;
        }
        // A self-relative reference points within its own root array by
        // construction (§3.9), so it inherits the container's root outright.
        if (relative) {
            out.Add({ croot, c.exact, nullptr, false, false, c.projected });
            continue;
        }
        if (!of || !croot || IsTemp(croot)) {
            out.Add({ croot, false });
            continue;
        }
        // Case 3: the container came from a caller, or its own root is only a
        // bound -- storage this function cannot enumerate may be behind it.
        // Read out of a caller's container, its stores say what it holds.
        // A holder of a frame around a nested function's or a function
        // value's body is no caller's storage: its stores are on record as
        // the activation's own are, and the body is checked again for a call
        // that finds them otherwise (FnSpec::envreads).
        auto global = croot->isglobal;
        if (c.exact && inplace && croot->heldholder) {
            NoteEnvRead(croot->heldholder);
            if (ContentsReadBack(croot->heldholder, of, out)) continue;
        }
        if (!global && (!c.exact || croot->ownerspec != CurRealFrame().spec)) {
            if (c.exact && inplace && croot->type && !IsTemp(croot) && croot->ownerspec &&
                OuterLocal(croot) && ContentsReadBack(croot, of, out))
                continue;
            // Following a stored owner reference leaves this component. Keep
            // its source for stores, but bound the next owner by the enclosing
            // class. Otherwise walking a cycle of owner references would grow
            // an unbounded sequence of synthetic .next.next component paths.
            if (ClassOf(of) == SC_ROOT && IsClassRoot(croot) && croot->componentowner) {
                auto base = croot;
                while (base->componentowner) base = base->componentowner;
                out.Add({ base, false, from });
                continue;
            }
            out.Add({ croot, false, from, false, classread });
            continue;
        }
        // A holder of the activation's whose stores say where what it holds
        // points: there.
        if (!global && inplace && ContentsReadBack(croot, of, out)) continue;
        // Only globals outlive globals (§11.1), so a global container's
        // pointee is owned by a global or by static data, whatever local scope
        // is open here. A local container's was reachable from this frame and
        // had to outlive the container, so its owner is a candidate at the
        // container's depth or shallower: each is an alternative, exact where
        // it is a variable's own storage, a bound where it is a parameter's.
        auto cands = RootCandidates(of, Depth(croot), global, !rt->cq, rt->kind == TY_REF);
        // Out of a slot, the pointee lies in no grow-shrink array's
        // elements: the store rule keeps every reference rooted at storage
        // whose grow-shrink array could hold one out of slots (§5.2), so that
        // storage owns nothing a slot holds. A bound stays, for the lifetime
        // it gives, and so does the owner of a whole grow-shrink array.
        if (slotread)
            erase_if(cands.alts, [&](const RootAlt &a) {
                return a.exact && GrowShrinkCanHold(a.root, of);
            });
        if (cands.None()) {
            // Nothing can own the pointee: the container itself bounds it.
            out.Add({ croot, false, from });
            continue;
        }
        for (auto &a : cands.alts) out.Add({ a.root, a.exact, from });
    }
    return out;
}

// Where a reference or slice read out of h, a holder of the activation's
// named exactly, points by what h holds (VarDef::contents), which every
// store into h since it was made added to (AddContents): one through a
// reference to h, at each place an inexact one may name (ShrinkTargets),
// and a callee's, a nested function's or a function value's, as its call
// maps it (ApplyCalleeStores). Where each root stored there is a variable's
// own storage exactly, static data, a class whose storage's views they are
// (RootAlt::classread), or a parameter's class bounding what its argument
// held (a holder parameter whose argument points into several arrays), what
// is read out of h is one of those, exactly as it was stored, one of the
// views, as a read out of the storage itself is, or the caller's storage
// behind the class, as a bound, though read out of h (RootAlt::from). The
// caller filled that storage before the call, so nothing in it can point
// into this activation's own variables. A store later in a loop
// body reaches the read on the next iteration, and a store of anything
// else there adds a root to h's contents or takes the mark off one, which
// the loop feeds back: it checks the read again. A root that only bounds
// what was stored (a holder copied out of a slot, Bounds) says nothing of
// which storage that is: false, and the read takes every candidate. A
// variable's own storage that cannot hold the pointee type `of` owns none of
// what was stored there for a reference or slice of this type: a view of
// another type stored beside it.
inline bool TypeCheck::ContentsReadBack(VarDef *h, TypeExpr *of, Roots &out) {
    if (!h->type || (IsRefOrSlice(h->type) && !h->componentowner)) return false;
    Roots r;
    auto known = false;
    for (auto &a : h->contents.alts) {
        if (a.classread) r.Add({ a.root, false, h, false, true });
        else if (!a.root) r.Add({ nullptr, a.exact });
        else if (a.exact) {
            if (!of || !a.root->type || CanContain(LoadType(a.root->type), of))
                r.Add({ a.root, true, h });
        }
        else if (IsClassRoot(a.root)) r.Add({ a.root, false, h });
        else return false;
        known = known || a.classread || a.exact || IsClassRoot(a.root);
    }
    if (!known) return false;
    out.Add(r);
    return true;
}

// Adds to out where a view of type t, or what a holder of type t holds,
// points when it was read out of the storage `at` names, by the record of
// that storage: a holder of the activation being checked, named exactly.
// False, with nothing added, where there is none. A body nested in the
// holder's function has none: the calls still running around it may have
// stored into the holder, which this does not ask (JoinOpenStores).
inline bool TypeCheck::HeldViewsAt(const RootAlt &at, TypeExpr *t, Roots &out) {
    auto h = at.root;
    if (!at.exact || !h || IsTemp(h) || !h->type || h->isglobal || h->contentbyteview)
        return false;
    if (!h->ownerspec || h->ownerspec != frames.back().spec || frames.back().isfunval) return false;
    return ContentsReadBack(h, IsRefOrSlice(t) ? PointeeOf(t) : nullptr, out);
}

// A byte view is stored in v's storage: the root struct v is a field of
// (RootComponent) holds one too from here on. A loop around the store feeds
// that back to what its head reads, as it does the view's roots (AddContents);
// what a parameter's storage holds as the body begins (`store` false) is no
// such change.
inline void TypeCheck::NoteByteViewIn(VarDef *v, bool store) {
    for (; v && !v->contentbyteview; v = v->componentowner) {
        v->contentbyteview = true;
        if (store) NoteFact(v, ActivationFloor(v));
    }
}

// The storage that store e put a byte view in may be one that the bodies on
// the path to it, from the one whose variable or parameter's class e's
// container is on, name by the class of another parameter as well, whatever
// their calls passed: each class that may hold the slot stored into, by the
// types its parameters lead to, holds a byte view from here on.
inline void TypeCheck::NoteByteViewAliases(const StoreEvent &e) {
    auto x = e.container;
    auto owner = x;
    while (owner->componentowner) owner = owner->componentowner;
    // The slot lies in storage of this type: a root struct's field, which no
    // other storage is, or what the path to it reached (StoreEvent::reached).
    auto base = x->componentbase;
    auto slotin = base ? LoadType(GetStructInst(base)->ftypes[x->componentfield])
                       : e.reached ? e.reached : x->type ? LoadType(x->type) : nullptr;
    auto overlaps = [&](TypeExpr *t) {
        return base && ClassOf(t) == SC_ROOT ? TypeEq(ast.PlainOf(t), base)
                                             : !slotin || TypesOverlap(t, slotin);
    };
    auto leads = [&](TypeExpr *t) {
        vector<TypeExpr *> ps;
        ReachedThroughRefs(t, ps);
        return any_of(ps.begin(), ps.end(), overlaps);
    };
    auto mark = [&](VarDef *v, TypeExpr *t) {
        if (!HoldsPlainRef(t)) return;
        if (ClassOf(t) != SC_ROOT) {
            if (overlaps(t) || leads(t)) NoteByteViewIn(v);
            return;
        }
        auto &ftypes = GetStructInst(t)->ftypes;
        for (size_t f = 0; f < ftypes.size(); f++) {
            auto ft = ftypes[f];
            if (!ft || !HoldsPlainRef(ft)) continue;
            auto same = base && TypeEq(ast.PlainOf(t), base) ? (int)f == x->componentfield
                                                              : !base && overlaps(LoadType(ft));
            if (same || leads(ft)) NoteByteViewIn(RootComponent(v, t, (int)f));
        }
    };
    set<FnSpec *> seen;
    for (auto fi = (int)frames.size() - 1; fi >= 0; fi--) {
        auto s = frames[fi].spec;
        if (!s || frames[fi].isfunval || !seen.insert(s).second) continue;
        if (!owner->isglobal && owner->ownerspec == s) break;
        for (size_t p = 0; p < s->params.size(); p++) {
            auto pt = s->argtypes[p];
            auto isdistinct = s->sf->params[p].isdistinct;
            auto each = [&](VarDef *cls, TypeExpr *t) {
                if (IsClassRoot(cls) && !isdistinct && MayAlias(cls, x)) mark(cls, t);
            };
            // A holder parameter's class stands for what its references lead
            // to, as a reference parameter's view does for the holder's there.
            vector<TypeExpr *> ps;
            if (IsRefOrSlice(pt)) each(ParamClass(s, p), PointeeOf(pt));
            else RefPointees(pt, ps);
            for (auto t : ps) each(ParamClass(s, p), t);
            if (auto view = ViewClassOf(s, p)) {
                ps.clear();
                RefPointees(LoadType(pt->ref->sub), ps);
                for (auto t : ps) each(view, t);
            }
        }
        // The classes of the activations around a class's own stand for
        // storage outside those, whose calls pass its own the store.
        if (find(s->classroots.begin(), s->classroots.end(), owner) != s->classroots.end()) break;
    }
}

// Whether a byte view is on record as stored in r's storage. A field of a
// root struct that a parameter's class only leads to, through the references
// its storage holds, has no record but that class's (RootArg::bytefields
// tells apart the fields of the root struct a parameter points at).
inline bool TypeCheck::ByteViewIn(VarDef *r) {
    for (; r; r = r->componentowner) {
        if (r->contentbyteview) return true;
        // A function may run again after any global store. A global
        // initializer itself only sees the stores preceding it.
        if (r->isglobal && !globalviews.empty() && CurRealFrame().spec) {
            auto g = r;
            while (g->componentowner) g = g->componentowner;
            if (globalviews.count({ g->globalindex, string(r->name) })) return true;
        }
        auto o = r->componentowner;
        if (!o || !IsClassRoot(o) ||
            (o->classpointee && TypeEq(ast.PlainOf(o->classpointee), r->componentbase)))
            return false;
    }
    return false;
}

// Where the owner is known, its own stores decide. During global
// initialization a body can also reach globals not yet declared.
inline bool TypeCheck::HoldsByteView(VarDef *r, TypeExpr *t) {
    return r && (ByteViewIn(r) || (r->heldholder && r->heldholder->contentbyteview) ||
                 (r == anyglobal && !globalviews.empty() && HasByteSlot(t)));
}

// Whether a value of type t is a view of read-only bytes, which a byte view
// may be, or holds one by value.
inline bool TypeCheck::HasByteSlot(TypeExpr *t) {
    if (IsRefOrSlice(t)) return t->cq && IsU8(PointeeOf(t));
    if (t->kind == TY_ARRAY) return HasByteSlot(t->arr->sub);
    return AnyField(t, [&](TypeExpr *ft) { return HasByteSlot(ft); });
}

inline bool TypeCheck::HoldsByteView(const Roots &at, TypeExpr *t) {
    return at.Any([&](const RootAlt &a) {
        if (!a.root) return !a.exact && !globalviews.empty() && HasByteSlot(t);
        if (IsTemp(a.root)) return false;
        // Read by a nested body as by the variable's name (FnSpec::envreads).
        if (a.root->type && OuterLocal(a.root)) NoteEnvRead(a.root);
        return HoldsByteView(a.root, t);
    });
}

inline bool TypeCheck::ReachesU8(TypeExpr *t) {
    vector<TypeExpr *> ps;
    ReachedThroughRefs(t, ps);
    return any_of(ps.begin(), ps.end(), [&](TypeExpr *pt) { return IsU8(pt); });
}

// Whether a value of type t that lies in the storage `at` names may lead to
// a byte view, by the record of that storage and of everything the
// references stored there lead to. At any step a call's result may be
// bounded by the holder it came from, whose contents still matter.
inline bool TypeCheck::LeadsToByteView(const Roots &at, TypeExpr *t) {
    if (!hasbyteviews || !ReachesU8(t)) return false;
    return HoldsByteView(ReachHeld(at, true), t);
}

// "was read out of `slots` and may point into `pool` or `spare`": the
// alternatives a read-back could not choose between, for the diagnostics of
// the rules that need one (§3.9).
inline string TypeCheck::ReadBackWhy(const Roots &r) {
    auto from = r.From();
    if (!from) return {};
    auto n = r.alts.size();
    auto global = BoundAnywhere(from);
    string s = global ? cat(from->name, " is a global var, which any function may bind, and may "
                                        "point into ")
                      : cat("it was read out of ", from->name, " and may point into ");
    for (size_t i = 0; i < n; i++) {
        auto &a = r.alts[i];
        if (i) s += i + 1 == n ? " or " : ", ";
        if (!a.root) { s += a.exact ? "static data" : "any global"; continue; }
        if (global && a.root == from) { s += "any global"; continue; }
        if (!a.exact && !a.root->type && !a.root->isglobal) s += "the caller's storage behind ";
        s += a.root->name;
    }
    return s;
}

// Whether a value of type t holds an `of` by value, at any depth.
inline bool TypeCheck::HoldsByValue(TypeExpr *t, TypeExpr *of, vector<TypeExpr *> &open) {
    if (TopConstEq(t, of) || LoadedTypeEq(t, of)) return true;
    for (auto o : open)
        if (TopConstEq(o, t)) return false;
    open.push_back(t);
    auto holds = t->kind == TY_ARRAY ? HoldsByValue(t->arr->sub, of, open)
                                     : AnyField(t, [&](TypeExpr *ft) {
                                           return HoldsByValue(ft, of, open);
                                       });
    open.pop_back();
    return holds;
}

// The places storage of type t holds `of`s in by value, counted up to 2: the
// elements of one array of them are one place; an `of` outside such an
// array, or inside another `of`, or in each element of an array of
// something else, or in a type that holds itself, makes more.
inline int TypeCheck::ElemArrayPlaces(TypeExpr *t, TypeExpr *of) {
    vector<TypeExpr *> within;
    auto again = false;
    function<int(TypeExpr *)> places = [&](TypeExpr *t) {
        vector<TypeExpr *> open;
        if (TopConstEq(t, of) || LoadedTypeEq(t, of)) return 2;
        if (t->kind == TY_ARRAY) {
            if (!TopConstEq(t->arr->sub, of) && !LoadedTypeEq(t->arr->sub, of))
                return HoldsByValue(t->arr->sub, of, open) ? 2 : 0;
            return AnyField(of, [&](TypeExpr *ft) { return HoldsByValue(ft, of, open); }) ? 2 : 1;
        }
        for (auto w : within) if (TopConstEq(w, t)) { again = true; return 0; }
        within.push_back(t);
        auto n = 0;
        EachFieldAgain(FieldRuns(t), [&](TypeExpr *ft) { n = min(2, n + places(ft)); });
        within.pop_back();
        return n;
    };
    auto n = places(t);
    return n && again ? 2 : n;
}

// Whether a reference to an `elem` rooted exactly at r is an element of the
// one array of them r's storage holds: r's storage holds `elem`s only there.
// A root has no path, so this is what tells the array a member is called on
// from a sibling field or element of the same variable (§3.3).
inline bool TypeCheck::OneArrayOf(VarDef *r, TypeExpr *elem) {
    if (!r) return false;
    if (r->type) return ElemArrayPlaces(r->type, elem) == 1;
    for (auto e : r->onearray)
        if (TopConstEq(e, elem) || LoadedTypeEq(e, elem)) return true;
    return false;
}

// The element types of the arrays a value of type t holds by value or leads
// to through its references, relative ones included: what a parameter of
// that type can reach an array of, where its class's storage may hold one
// (RootArg::onearray).
inline void TypeCheck::ArrayElemsReached(TypeExpr *t, vector<TypeExpr *> &out,
                                         vector<TypeExpr *> &open) {
    for (auto o : open)
        if (TopConstEq(o, t)) return;
    open.push_back(t);
    if (t->kind == TY_REF) {
        ArrayElemsReached(LoadType(t->ref->sub), out, open);
    } else if (t->kind == TY_SLICE) {
        ArrayElemsReached(t->sub, out, open);
    } else if (t->kind == TY_ARRAY) {
        auto sub = ast.PlainOf(t->arr->sub);
        auto seen = false;
        for (auto e : out) seen = seen || TopConstEq(e, sub);
        if (!seen) out.push_back(sub);
        ArrayElemsReached(t->arr->sub, out, open);
    } else {
        EachFieldAgain(FieldRuns(t), [&](TypeExpr *ft) { ArrayElemsReached(ft, out, open); });
    }
}

// Reuse only complete graphs. An unfinished graph still follows the original
// traversal, including its lazy instantiation and diagnostics. Each list is
// in first-appearance order; merging preserves the specialization key's order.
inline void TypeCheck::AppendArrayElemsReached(TypeExpr *t, vector<TypeExpr *> &out) {
    if (typesbuilding || !stabletypes.Ready(t)) {
        vector<TypeExpr *> open;
        ArrayElemsReached(t, out, open);
        return;
    }
    // A reference or slice reaches what its pointee does, and a struct type
    // what its instance's fields do, so every type leading to one instance
    // shares its answer; each specialization has types of its own.
    auto root = t;
    while (root->kind == TY_REF || root->kind == TY_SLICE)
        root = root->kind == TY_REF ? root->ref->sub : root->sub;
    auto key = root->kind == TY_STRUCT ? (const void *)root->struc->inst : t;
    auto it = arrayelements.find(key);
    if (it == arrayelements.end()) {
        vector<TypeExpr *> elems, open;
        ArrayElemsReached(t, elems, open);
        it = arrayelements.emplace(key, std::move(elems)).first;
    }
#ifndef NDEBUG
    // Assertion builds continuously compare cached answers with the original
    // algorithm, including order and const/storage distinctions.
    vector<TypeExpr *> check, open;
    ArrayElemsReached(t, check, open);
    assert(TypeArgsEq(check, it->second));
#endif
    // A list holds each type once, so it needs merging only into another.
    if (out.empty()) {
        out = it->second;
        return;
    }
    for (auto e : it->second) {
        auto found = false;
        for (auto x : out) if (TypeEq(x, e)) { found = true; break; }
        if (!found) out.push_back(e);
    }
}

// Whether a reference or slice handed back to the array member called on is
// known to point into that very array: rooted exactly where the receiver is
// (§9.2), in storage holding the element type only as that array's elements.
// A parameter in a pool class points into that global pool (§3.9), so it is
// rooted there as exactly as a local one.
inline bool TypeCheck::RootedAtReceiver(const Val &rv, const Val &av, TypeExpr *elem) {
    if (!av.Exact() || !rv.Exact()) return false;
    auto recvroot = rv.Root(), aroot = av.Root();
    auto recvpool = PoolOf(recvroot);
    if (aroot != recvroot && !(recvpool && PoolOf(aroot) == recvpool))
        return false;
    return OneArrayOf(recvroot, elem);
}

// Where a standard library body is checked for the program's call, the
// argument that call passes for the parameter whose class root is `root`:
// what a diagnostic relocated to the call (LibraryCallLocation) names
// instead of the library's parameter. "" for any other root.
inline string TypeCheck::LibraryParamArg(VarDef *root) {
    auto &f = CurRealFrame();
    if (!root || !f.spec || !f.call || !ast.StdlibFile(f.sf->line.fileidx)) return "";
    auto an = f.call->ValueArgNodes();
    for (size_t p = 0; p < f.spec->params.size() && p < an.size(); p++)
        if (ParamClass(f.spec, p) == root) return ExprStr(an[p]);
    return "";
}

// The same, required of what member `op` is handed.
inline void TypeCheck::CheckRootedAtReceiver(Call *c, const char *op, const Val &rv,
                                             const Val &av, TypeExpr *elem, const char *what,
                                             const char *sec) {
    if (RootedAtReceiver(rv, av, elem)) return;
    if (av.None() || rv.None()) return;   // Nowhere yet (RefProvOf).
    auto why = av.Exact() ? string() : ReadBackWhy(av);
    auto root = av.Root() ? av.Root()->name : string_view("static data");
    // Rooted where the receiver is, but in storage that may hold the element
    // elsewhere too: a root says which variable, not which part of it.
    auto shared = av.Exact() && rv.Exact() && av.Root() && av.Root() == rv.Root();
    // A library function's parameter has no root of its own: its body is
    // checked once for every caller's argument.
    auto arg = av.Exact() ? LibraryParamArg(av.Root()) : string();
    Error(c, cat(".", op, " needs ", what, " rooted at the array itself (", sec, "); ",
                 !why.empty() ? why
                 : !arg.empty() ? cat("this one is ", arg, ", which ", CurRealFrame().sf->name,
                                      " takes as a parameter, from any root")
                 : !av.Exact() ? cat("this one's root is not known exactly, only that it "
                                     "outlives ", root)
                 : shared ? cat("this one is rooted at ", av.Root()->type ? "" : "the caller's "
                                "storage behind ", root, ", which may hold ", TypeStr(elem),
                                " values outside that array")
                 : cat("this one is rooted at ", root)));
}

}  // namespace goose
