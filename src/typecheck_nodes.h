// Goose compiler — the per-node typecheck implementations (the Check virtual):
// the pass reads top to bottom here; the shared machinery (calls, control
// flow, literals' construction rules) is TypeCheck's, typecheck.h and the
// typecheck_*.h it lists. Values may denote references; the CheckValue,
// CheckArg and Operand wrappers apply transparency.
#pragma once

namespace goose {

inline Val IntLit::Check(TypeCheck &tc, TypeExpr *) {
    Val v;
    v.type = tc.ast.inttypes[uns ? IS_U64 : IS_I64];
    if (fixedtype) { v.type = fixedtype; v.nonneg = uns || val >= 0; return v; }
    v.ck = CK_INT;
    v.ival = val;
    v.uns = uns;
    v.nonneg = uns || val >= 0;
    return v;
}

inline Val FltLit::Check(TypeCheck &tc, TypeExpr *) {
    Val v;
    v.type = tc.ast.flttypes[FS_F64];
    if (fixedtype) { v.type = fixedtype; return v; }
    v.ck = CK_FLT;
    v.fval = val;
    return v;
}

inline Val BoolLit::Check(TypeCheck &tc, TypeExpr *) {
    Val v;
    v.type = tc.ast.booltype;
    return v;
}

inline Val NullLit::Check(TypeCheck &tc, TypeExpr *expected) {
    Val v;
    v.isnull = true;
    v.writable = true;   // Nothing to write: fits a writable slot or parameter.
    // Its own type only matters when nothing adapts it; FitsAt checks isnull.
    v.type = expected && (IsOptional(expected) || IsIndexOpt(expected)) ? expected : tc.nulltype;
    return v;
}

// `self` is consumed by CheckInits in the only position that gives it a
// meaning, so reaching the general expression path means it is misplaced.
inline Val SelfRef::Check(TypeCheck &tc, TypeExpr *) {
    tc.Error(this, "self is only valid as the initializer of a non-optional "
                   "relative-reference field of the literal containing it (§3.9)");
}

// A string literal is a `const u8[:]` into static data (§3.7), copyable
// into any u8 array type.
inline Val StrLit::Check(TypeCheck &tc, TypeExpr *expected) {
    Val v;
    v.strlit = true;
    v.Set(nullptr, true);   // Static data owns what it holds.
    v.writable = false;
    if (expected) {
        // A string literal constructs any u8-element array type (§3.7).
        if (expected->kind == TY_ARRAY && IsU8(expected->arr->sub)) {
            tc.CheckArrayCount(this, expected, (int64_t)val.size());
            if (expected->arr->akind == A_FIXED &&
                tc.ArraySize(expected->arr) != (int64_t)val.size())
                tc.Error(this, cat("string literal of length ", (int64_t)val.size(),
                                   " does not fit ", tc.TypeStr(expected)));
            if (expected->arr->akind == A_LIMITED && expected->arr->sizeexpr &&
                tc.ArraySize(expected->arr) < (int64_t)val.size())
                tc.Error(this, cat("string literal of length ", (int64_t)val.size(),
                                   " exceeds the capacity of ", tc.TypeStr(expected)));
            v.type = expected;
            return v;
        }
        if (expected->kind == TY_SLICE && IsU8(expected->sub)) {
            v.type = tc.cu8slice;
            return v;
        }
    }
    v.type = tc.cu8slice;
    return v;
}

inline Val Ident::Check(TypeCheck &tc, TypeExpr *) {
    if (!expansionerror.empty()) tc.Error(this, string(expansionerror));
    if (auto vd = bound ? bound : tc.LookupVar(name, ns, this)) {
        vdef = vd;
        linearmove = false;
        if (tc.deferbodies) tc.NoteDeferMention(vd);
        tc.RequireAssigned(vd, this);
        if (vd->linear) tc.UseLinear(vd, this);
        Val v;
        // A writable reference to an optional index may make it null at any
        // time, a region that had narrowed it before included (§3.11).
        auto narrowed = vd->refwrite && IsIndexOpt(vd->type) ? nullptr : vd->narrowed;
        auto t = narrowed ? narrowed : vd->type;
        v.type = tc.LoadType(t);
        if (IsIndexT(t) && IsIndexOpt(vd->type) && !IsIndexOpt(t)) {
            // Known not to be null: the index it holds, as a value. A
            // reference to the variable is one to storage that null fits.
            vd->narrowuse = this;
            v.writable = true;
        } else if (IsRefOrSlice(t)) {
            v.SetProv(tc.RefProvOf(vd));
            v.lvalue = t->kind == TY_SLICE;   // A slice variable is storage; a reference is the pointee's path.
            if (v.lvalue) {
                v.slot.Set(vd, true);
                // As writable as `&` of the variable is (CheckLValue, CheckRefOf).
                v.slot.writable = v.writable && !vd->copybind && !(vd->type && vd->type->cq);
                v.hasslot = true;
            }
        } else if (vd->unsized) {
            // A literal parameter (§7.7): a constant of unknown value, no
            // storage, adapting where it is used.
            v.unsized = true;
            v.unsizedparam = vd->unsizedorigin ? vd->unsizedorigin : vd;
        } else {
            v.Set(vd, true);
            v.byteview = tc.HoldsByteView(vd, v.type);
            v.writable = !vd->copybind && !vd->parindex && !(vd->type && vd->type->cq);
            v.reusable = vd->reusable;
            v.nonneg = vd->nonneg;
            if (vd->nonneg) v.nonnegfrom = vd;
            if (vd->constlit && vd->type->kind == TY_FLT) {
                v.litfloat = true;
                if (vd->constflt) {
                    v.ck = CK_FLT;
                    v.fval = vd->constfval;
                }
                v.constfrom = vd;
            } else if (vd->constnot) {
                v.flexint = v.notconst = true;
                v.litlo = v.lithi = ~vd->constval;
                v.constfrom = vd;
            } else if (vd->constlit) {
                v.ck = CK_INT;
                v.ival = vd->constval;
                v.uns = vd->constuns;
                v.constfrom = vd;
            }
            v.lvalue = true;
            if (tc.HoldsPlainRef(v.type)) {
                // What the references inside point at: a global's contents
                // are rooted at globals or static data; a local's are what
                // was stored into it so far, a loop's later iterations'
                // stores included (CheckLoopPasses), which is nothing where
                // only nulls and empty slices were.
                v.holderset = true;
                v.holderfrom = vd;
                if (vd->isglobal) v.contents.Set(nullptr, false);
                else v.contents = vd->contents;
            }
        }
        v.basevar = vd;
        tc.NoteOuterRead(vd);
        tc.ParCapture(vd, v, this);
        return v;
    }
    // A type parameter bound to a function value, or a named function: a
    // compile-time function value (§7.6). One bound to a type is no value.
    const FnValBind *fb;
    if (auto t = tc.LookupTypeParam(name, fb)) {
        if (t->kind == TY_CONSTARG) {
            genericint = t->constarg;
            Val v;
            v.type = tc.ast.inttypes[IS_I64];
            v.nonneg = *genericint >= 0;
            return v;
        }
        tc.Error(this, cat("type parameter ", name, " is bound to the type ", tc.TypeStr(t),
                           ", not a value"));
    }
    if (fb) {
        Val v;
        v.type = tc.fntype;
        v.fnv = *fb;
        return v;
    }
    FnSpec *env = nullptr;
    if (auto fns = tc.LookupLocalFns(name, env); !fns.empty()) {
        fnref = fns[0];
        WarnDeprecatedValue(tc, this, fns);
        Val v;
        v.type = tc.fntype;
        v.fnv = tc.LocalFnValue(fns, env);
        return v;
    }
    if (auto &cands = tc.ast.LookupFunctions(name, ns); !cands.empty()) {
        fnref = cands[0];
        WarnDeprecatedValue(tc, this, cands);
        for (auto sf : cands)
            if (sf->brokensig) throw Abandoned {};
        Val v;
        v.type = tc.fntype;
        v.fnv.named = cands[0];
        if (cands.size() > 1) v.fnv.set = &cands;
        return v;
    }
    tc.Error(this, cat("unknown identifier: ", name));
}

inline Val ArrayLit::Check(TypeCheck &tc, TypeExpr *expected) {
    Val v;
    TypeCheck::LitDeep deep;
    if (capexpr) {
        // [..cap]: an empty limited array with a runtime capacity (§5.3).
        tc.CheckIntAny(capexpr);
        if (!expected || expected->kind != TY_ARRAY ||
            expected->arr->akind != A_LIMITED || expected->arr->sizeexpr)
            tc.Error(this, "[..cap] constructs a limited array of construction-time "
                           "capacity; it needs a T[..] destination");
        v.type = expected;
        return v;
    }
    // Whether each element adapts as a literal would (Val::litelems).
    auto litelems = true;
    int64_t litlo = INT64_MAX, lithi = INT64_MIN;
    auto noteelem = [&](const Val &ev) {
        int64_t lo = 0, hi = 0;
        if (ev.litelems) lo = ev.litlo, hi = ev.lithi;
        else if (!TypeCheck::IntConsts(ev, lo, hi) && !TypeCheck::LitFloat(ev)) litelems = false;
        litlo = std::min(litlo, lo);
        lithi = std::max(lithi, hi);
    };
    auto setlitelems = [&]() {
        v.litelems = litelems;
        v.litlo = litlo;
        v.lithi = lithi;
    };
    TypeExpr *elem = nullptr;
    int64_t wantcount = -1;
    int64_t capacity = -1;   // A limited array's static capacity, which the literal must fit.
    // The array a literal is where the destination names no array type: a
    // fixed one, or a T[] when the elements are not fixed-size, since only
    // variable and grow-only arrays hold those (§3.3).
    auto natural = [&](int64_t count) {
        if (elem == tc.fntype) tc.Error(this, "function values cannot be stored in arrays (§7.6)");
        tc.NoZeroSizeElement(elem, line);
        auto t = tc.ClassOf(elem) == SC_FIXED ? tc.ast.ArrayOf(elem, A_FIXED, line, count)
                                             : tc.ast.ArrayOf(elem, A_VAR, line);
        tc.ValidateType(t, line, VT_LOCAL);
        return t;
    };
    auto atslice = expected && expected->kind == TY_SLICE;
    if (expected && expected->kind == TY_ARRAY) {
        elem = expected->arr->sub;
        if (expected->arr->akind == A_FIXED) wantcount = tc.ArraySize(expected->arr);
        if (expected->arr->akind == A_LIMITED && expected->arr->sizeexpr)
            capacity = tc.ArraySize(expected->arr);
    } else if (expected && expected->kind == TY_SLICE) {
        elem = expected->sub;
    }
    if (fillval) {
        auto cnt = tc.FillCount(fillcount);
        if (cnt < 0) tc.Error(this, "array fill count cannot be negative");
        tc.CheckArrayCount(this, expected, cnt);
        // Later passes consume the evaluated count, not its unchecked source
        // expression. In particular every construction path expects IntLit,
        // even when the source used arithmetic or a named constant (§4.2).
        fillcount = tc.ast.New<IntLit>(fillcount->line, cnt);
        fillcount->exprtype = tc.ast.inttypes[IS_I64];
        TypeCheck::SlotScope ss(tc, true);
        auto ev = tc.CheckValue(fillval, elem);
        if (!elem) {
            tc.NoUntypedEmptyArray(ev, fillval, "the array literal around it");
            elem = ev.type;
        }
        // A fill evaluates its operand once even at count zero (§4.2).
        if (cnt != 1 && tc.HoldsLinear(elem) && !tc.HoldsNothing(fillval))
            tc.Error(fillval, cat("an array fill of ", cnt, " elements would ",
                                  cnt ? "copy" : "drop", " a linear value of type ",
                                  tc.TypeStr(elem), " (§5.5): supply each element separately"));
        if (cnt) tc.NoteLitElem(deep, fillval, ev, elem);
        noteelem(ev);
        if (wantcount >= 0 && cnt != wantcount)
            tc.Error(this, cat("fill count ", cnt, " does not match array size ", wantcount));
        if (capacity >= 0 && cnt > capacity)
            tc.Error(this, cat("fill count ", cnt, " exceeds the capacity of ",
                               tc.TypeStr(expected)));
        v.type = expected && expected->kind == TY_ARRAY ? expected : natural(cnt);
        if (atslice) tc.NoTemporaryLiteral(this, v.type);
        v.Set(tc.TempRoot(), false);
        tc.HolderFromLit(v, deep);
        setlitelems();
        return v;
    }
    if (elems.empty() && !fillval && expected && expected->kind == TY_SLICE && expected->lq) {
        // [] at a linear slice is the empty run, which holds nothing and
        // views nothing (§5.5): what a take()
        // leaves behind. It points nowhere, so a variable it initializes
        // takes its first binding from the run it is given later, at
        // whatever depth that one's pool is.
        v.type = expected;
        v.SetUnknown();
        v.writable = true;
        return v;
    }
    if (elems.empty() && !elem) {
        // [] adapts to any array type; callers re-check with an expected type
        // or report the missing context.
        v.emptyarr = true;
        v.type = tc.ast.ArrayOf(tc.ast.voidtype, A_FIXED, line, 0);
        return v;
    }
    tc.CheckArrayCount(this, expected, (int64_t)elems.size());
    for (auto &e : elems) {
        TypeCheck::SlotScope ss(tc, true);   // An element is a slot (§9.5).
        auto ev = tc.CheckValue(e, elem);
        if (!elem) {
            tc.NoUntypedEmptyArray(ev, e, "the array literal around it");
            elem = ev.type;
        }
        tc.NoteLitElem(deep, e, ev, elem);
        noteelem(ev);
    }
    if (elem->kind == TY_VOID) tc.Error(this, "cannot infer array element type");
    if (wantcount >= 0 && (int64_t)elems.size() != wantcount)
        tc.Error(this, cat((int64_t)elems.size(), " element(s) do not fill ",
                           tc.TypeStr(expected)));
    if (capacity >= 0 && (int64_t)elems.size() > capacity)
        tc.Error(this, cat((int64_t)elems.size(), " element(s) exceed the capacity of ",
                           tc.TypeStr(expected)));
    v.type = expected && expected->kind == TY_ARRAY ? expected
                                                    : natural((int64_t)elems.size());
    if (atslice) {
        // A literal in slice position materializes a temporary fixed array.
        tc.NoTemporaryLiteral(this, v.type);
    }
    // Anything that views the literal rather than building a destination
    // from it views a temporary (§9.2), whose elements point where its
    // holder root says.
    v.Set(tc.TempRoot(), false);
    tc.HolderFromLit(v, deep);
    setlitelems();
    return v;
}

inline Val StructLit::Check(TypeCheck &tc, TypeExpr *expected) {
    tc.ExpandInitializers(inits);
    auto expandednamed = !inits.empty() && !inits[0].name.empty();
    for (auto &fi : inits)
        if (expandednamed != !fi.name.empty())
            tc.Error(fi.val, "struct literal mixes named and positional initializers");
    fieldindices.clear();
    sinst = nullptr;
    einst = nullptr;
    variant = nullptr;
    if (!implicit) tc.ConstNamesIn(type);
    auto t = tc.Subst(type);
    // A name that names nothing is no type to build here: say unknown type,
    // as a declaration's does. Subst leaves an unbound generic as it is for
    // ValidateType to report, and a literal's type is none ValidateType sees;
    // an opaque name stands for an exemplar's type variable, which keeps the
    // construction error below.
    if (t->kind == TY_GENERIC && !t->named->opaque)
        tc.Error(this, cat("unknown type: ", t->named->name));
    if (t->kind == TY_VARIANT) {
        if (t->var->adt->kind != TY_ENUM)
            tc.Error(this, cat("variant literal of non-ADT type ", tc.TypeStr(t->var->adt)));
        auto ei = tc.GetEnumInst(t->var->adt);
        auto var = t->var->variant;
        auto vi = ei->en->VariantIndex(var);
        einst = ei;
        variant = var;
        Val v;
        // The mode comes from the receiving declaration (§3.5); a literal
        // adapts to either, or stands as a first-class variant value (§8.2).
        // Which it is decides what `self` inside it denotes, so settle the
        // type before the initializers are checked.
        v.type = expected && expected->kind == TY_ENUM && tc.SameAdt(expected, t->var->adt)
                     ? expected : t;
        auto deep = tc.CheckInits(this, var->fields, ei->vftypes[vi], ei->en->name, v.type);
        v.Set(tc.TempRoot(), false);   // A temporary, as an array literal is.
        tc.HolderFromLit(v, deep);
        return v;
    }
    if (t->kind == TY_STRUCT) {
        auto st = t->struc->st;
        if (t->struc->args.empty() && !st->generics.empty()) {
            // Infer the struct's generics from the field initializers as
            // written, in the order written: the first to bind a parameter
            // binds it. A check after the first finds them as CheckInits
            // left them, in declaration order beside the defaults it put in,
            // which belong to the declaration's environment and to the type
            // the first inference gave; the source order it kept
            // (sourcefieldindices) picks out the written ones.
            vector<FieldInit *> written;
            if (sourcefieldindices.empty()) {
                for (auto &fi : inits) written.push_back(&fi);
            } else {
                for (auto idx : sourcefieldindices)
                    for (auto &fi : inits)
                        if (fi.name == st->fields[idx].name) written.push_back(&fi);
            }
            vector<pair<string_view, TypeExpr *>> b;
            auto named = !written.empty() && !written[0]->name.empty();
            auto pos = 0;
            // Later initializers see the effects of earlier ones. CheckInits
            // checks the whole list again with the inferred field types.
            optional<TypeCheck::FlowMark> entry;
            for (auto fi : written) {
                Field *field = nullptr;
                if (named) {
                    for (auto &f2 : st->fields)
                        if (!f2.ispad && f2.name == fi->name) { field = &f2; break; }
                } else {
                    while (pos < (int)st->fields.size() && st->fields[pos].ispad) pos++;
                    if (pos < (int)st->fields.size()) field = &st->fields[pos++];
                }
                if (!field) continue;  // Reported properly below.
                // `self` says nothing about the arguments (its type is the
                // literal's own), and has no meaning outside CheckInits.
                if (Is<SelfRef>(fi->val)) continue;
                if (!entry && TypeCheck::MayAffectFlow(fi->val)) entry = tc.MarkFlow();
                auto av = tc.CheckV(fi->val, nullptr);
                fi->val->exprtype = av.type;
                // The value's own type is what binds the arguments.
                tc.JudgeCastAt(fi->val, nullptr, av);
                auto nt = tc.NaturalType(av);
                // The shape-changing coercion generics see through, as a
                // call's do: an array, or a reference to one, meeting a
                // slice field is a slice of its elements (§3.10).
                if (nt && !tc.BindTypes(field->type, nt, b) && field->type->kind == TY_SLICE) {
                    auto at = IsPlainRef(nt) ? nt->ref->sub : nt;
                    if (at->kind == TY_ARRAY) tc.BindTypes(field->type->sub, at->arr->sub, b);
                }
            }
            if (entry) tc.RewindFlow(*entry);
            vector<TypeExpr *> args;
            for (auto &g : st->generics) {
                TypeExpr *bound = nullptr;
                for (auto &[n, bt] : b) if (n == g.name) bound = bt;
                if (!bound)
                    tc.Error(this, cat("cannot infer generic parameter ", g.name, " of ",
                                       st->name, "; use ", st->name, "<...> { }"));
                args.push_back(bound);
            }
            t = tc.ast.StructOf(st, std::move(args), line);
        }
        auto inst = tc.GetStructInst(t);
        sinst = inst;
        if (st->isroot) {
            if (tc.rootinit != this || !tc.rootowner)
                tc.Error(this, "a root owner must be constructed directly at its declaration");
            tc.rootowner->type = t;
            for (size_t i = 0; i < inst->ftypes.size(); i++)
                if (inst->ftypes[i]) tc.RootComponent(tc.rootowner, t, (int)i);
        }
        // Starting a coroutine is the use of it that a call is of a function.
        if (st->coro) WarnDeprecatedFn(tc, this, st->coro);
        auto deep = tc.CheckInits(this, st->fields, inst->ftypes, st->name, t);
        Val v;
        v.type = t;
        v.Set(tc.TempRoot(), false);
        tc.HolderFromLit(v, deep);
        return v;
    }
    tc.Error(this, cat("cannot construct a value of type ", tc.TypeStr(t), " with a literal"));
}

inline Val Unary::Check(TypeCheck &tc, TypeExpr *) {
    litfloat = false;
    flexint = false;
    tc.ForgetCastAlt(this);
    if (op == T_BITAND) return tc.CheckRefOf(this);
    auto v = tc.Operand(child, op == T_NOT);
    if (op == T_NOT) {
        if (tc.TestOptIndex(child, v)) {
            Val r;
            r.type = tc.ast.booltype;
            return r;
        }
        // Optionals are testable like conditions (§3.8 truthiness).
        auto t = tc.LoadType(v.type);
        if (t->kind != TY_BOOL && !IsOptional(t))
            tc.Error(this, cat("! requires bool, got ", tc.TypeStr(t)));
        Val r;
        r.type = tc.ast.booltype;
        return r;
    }
    if (auto t = tc.LoadType(v.type); IsOpaque(t)) {
        Val r;
        r.type = t;
        return r;
    }
    auto r = tc.NumericUnary(this, v, false);
    tc.JudgeUnaryCast(this, child, r);
    return r;
}

// Keep operator-specific temporaries in helpers: this frame stays on the
// native stack while an operand checks a whole chain of callees.
inline Val Binary::Check(TypeCheck &tc, TypeExpr *) {
    litfloat = false;
    flexint = false;
    tc.ForgetCastAlt(this);
    if (op == T_DOTEQ || op == T_DOTNEQ) return tc.CheckRefIdentity(this);
    if (op == T_ANDAND || op == T_OROR) return tc.CheckLogical(this);
    // An == of an array and a slice checks its operands again, as slices
    // (CheckBinaryResult): from here, where they may do anything to the flow.
    TypeCheck::FlowMark entry;
    auto marked = (op == T_EQ || op == T_NEQ) &&
                  (TypeCheck::MayAffectFlow(left) || TypeCheck::MayAffectFlow(right));
    if (marked) entry = tc.MarkFlow();
    auto equality = op == T_EQ || op == T_NEQ;
    auto lv = tc.Operand(left, equality);
    auto rv = tc.Operand(right, equality);
    return tc.CheckBinaryResult(this, lv, rv, marked ? &entry : nullptr);
}

inline Val Dot::Check(TypeCheck &tc, TypeExpr *) {
    TypeCheck::DestScope ds(tc, TypeCheck::Dest {});
    if (incomplete) tc.IncompleteDot(this);
    // EnumName.Variant, or EnumName<T>.Variant of a generic enum: a
    // payload-less variant constant (§3.5).
    if (enumtype) {
        tc.ConstNamesIn(enumtype);
        auto t = tc.Subst(enumtype);
        if (t->kind != TY_ENUM)
            tc.Error(this, cat(tc.TypeStr(t), " is not an enum: it has no variant ", name));
        return tc.CheckVariantConst(this, t->enu->en, t);
    }
    if (auto id = Is<Ident>(obj); id && id->expansionerror.empty()) {
        const FnValBind *fb;
        if (!tc.LookupVar(id->name, id->ns) && !tc.LookupTypeParam(id->name, fb) && !fb)
            if (auto en = tc.ast.LookupEnum(id->name, id->ns))
                return tc.CheckVariantConst(this, en);
    }
    auto start = tc.FilledRoot(this);
    TypeCheck::Saved<Ident *> filled(tc.cur.filledroot, start ? start : tc.cur.filledroot);
    auto ov = tc.CheckV(obj, nullptr);
    if (tc.IsUntypedEmptyArray(ov.type)) tc.NoUntypedEmptyArray(ov, obj, cat(".", name));
    obj->exprtype = ov.type;
    auto t = ov.type;
    if (t->kind == TY_REF) {
        if (t->ref->optional) tc.OptionalDerefError(obj, this);
        t = t->ref->sub;  // Auto-deref; ov's roots are already the pointee's owner.
        // As DerefLValue.
        ov.ClearReads();
        ov.reached = tc.LoadType(t);
    }
    tc.CheckAccessorOwner(this, accessorowner, t);
    // Builtin properties (.len/.cap) from the table.
    if (auto bd = LookupBuiltin(name); bd && (bd->flags & BF_PROPERTY)) {
        if (RecvKindOf(t) & bd->recv) {
            member = bd->kind;
            tc.ParLengthRead(ov, obj, t);
            Val v;
            assert(bd->rets[0] == 'i');
            v.type = tc.ast.inttypes[IS_I64];
            v.nonneg = true;   // A length or capacity is in [0, 2^48] (§10.4).
            return v;
        }
        if (t->kind == TY_ARRAY || t->kind == TY_SLICE)
            tc.Error(this, cat(".", name, " is not available on ", tc.TypeStr(t)));
    }
    TypeCheck::LVal lv;
    lv.type = t;
    lv.SetProv(ov);
    lv.intemp = tc.TempContents(ov, lv.contents);
    lv.paruse = ov.paruse;
    auto rootfield = t->kind == TY_STRUCT && tc.GetStructInst(t)->st->isroot;
    tc.ResolveMemberLValue(lv, this);
    if (rootfield) tc.ParUseRoots(lv);
    if (lv.intemp) tc.NoRelRefTempRead(obj, t, lv.type);
    auto v = tc.ContainerRead(lv, this);
    v.paruse = lv.paruse;
    v.parown = ov.parown && ov.type->kind != TY_REF;
    return v;
}

inline Val Call::Check(TypeCheck &tc, TypeExpr *expected) { return tc.CheckCall(this, expected); }

inline Val Index::Check(TypeCheck &tc, TypeExpr *) {
    TypeCheck::DestScope ds(tc, TypeCheck::Dest {});
    return tc.ContainerRead(tc.CheckLValue(this));
}

inline Val SliceExpr::Check(TypeCheck &tc, TypeExpr *) {
    TypeCheck::DestScope ds(tc, TypeCheck::Dest {});
    auto lv = tc.LValueBase(obj, cmpview);
    auto crossed = lv.type->kind == TY_REF;
    tc.DerefLValue(lv, obj);
    crossed = crossed || lv.type->kind == TY_SLICE;
    tc.SliceProvenance(lv, obj);
    tc.ReapplyParCapture(lv, crossed);
    TypeExpr *elem;
    if (lv.type->kind == TY_SLICE) elem = lv.type->sub;
    else if (lv.type->kind == TY_ARRAY) elem = lv.type->arr->sub;
    else tc.Error(this, cat("cannot slice a value of type ", tc.TypeStr(lv.type)));
    if (lv.intemp) tc.NoRelRefTempRead(obj, lv.type, elem);
    if (lo) tc.CheckIntAny(lo);
    if (hi) tc.CheckIntAny(hi);
    if (lo && tc.ClassOf(elem) != SC_FIXED) tc.CheckCursorBound(this, lv.type);
    Val v;
    v.type = tc.ast.SliceOf(elem, line);
    v.SetProv(lv);
    v.reusable = false;   // A view of a pool is not the pool.
    if (lv.type->cq) v.writable = false;   // A const field's or element's, as a variable's.
    v.type->cq = !v.writable;   // A slice of read-only storage is a `const T[:]` (§9.5).
    return v;
}

inline Val AsCast::Check(TypeCheck &tc, TypeExpr *) {
    TypeCheck::DestScope ds(tc, TypeCheck::Dest {});
    // A conversion the checker inserted is checked again as the integer it
    // converts, which its destination or operator converts again
    // (TypeCheck::ToFloat).
    if (implicit) return tc.Operand(child);
    tc.ForgetCastAlt(this);
    // The operand as checked, which is also what an argument without the
    // cast would pass (TypeCheck::JudgeCallCasts).
    auto raw = tc.CheckV(child, nullptr);
    auto cv = tc.DecayRef(raw);
    child->exprtype = cv.type;
    auto st = tc.LoadType(cv.type);
    // To or from an exemplar's opaque type (TypeCheck::CheckExemplars): the
    // type the code says the value has.
    Val ov;
    if (IsOpaque(st)) {
        totype = ov.type = tc.Subst(type);
        return ov;
    }
    if (!IsIntT(st) && st->kind != TY_FLT)
        tc.Error(this, cat("as requires a numeric source, got ", tc.TypeStr(st)));
    auto tt = tc.Subst(type);
    // An optional index converts to an index of its array alone, which a
    // null fails as an index past the end does: the null is above every
    // length (§3.11).
    if (IsIndexOpt(st) &&
        !(IsIndexT(tt) && tt->ix->arr == st->ix->arr && !tt->ix->upto && !tt->ix->opt))
        tc.OptIndexError(child, st);
    if (IsOpaque(tt)) {
        totype = ov.type = tt;
        return ov;
    }
    if (tt->lq) {
        tc.ValidateLinear(tt, line, VT_LOCAL);
        if (!tc.InTrusted())
            tc.Error(this, cat("a numeric cast cannot create a ", tc.TypeStr(tt),
                               ": only a trusted fn may begin a linear obligation"));
    }
    if (tt->kind == TY_INT && tt->intstorage == IS_VARINT)
        tc.Error(this, "cannot cast to varint (varints are written at construction only)");
    if (tt->kind != TY_INT && tt->kind != TY_FLT)
        tc.Error(this, cat("as can only convert between numeric types, not to ", tc.TypeStr(tt)));
    Val v;
    totype = v.type = tt;
    // Into an index or bound type the conversion is a bounds check, made in
    // every build, which no unchecked form skips; a conversion with a
    // check of its own is never redundant (§3.11).
    if (tt->ix) {
        if (unchecked)
            tc.Error(this, cat("as! cannot make a ", tc.TypeStr(tt), ": only the checked `as` "
                               "converts into an index type (§3.11)"));
        if (!IsIntT(st))
            tc.Error(this, cat("only an integer converts to ", tc.TypeStr(tt), ", not ",
                               tc.TypeStr(st), " (§3.11)"));
        tc.RequireIndexArray(tt, this, cat("converting to ", tc.TypeStr(tt)));
        auto at = tt->ix->arr->type;
        if (at && IsArrayKind(at, A_FIXED) && cv.ck == CK_INT) {
            auto len = tc.ArraySize(at->arr);
            auto ok = (cv.uns || cv.ival >= 0) &&
                      (tt->ix->upto ? (uint64_t)cv.ival <= (uint64_t)len
                                    : (uint64_t)cv.ival < (uint64_t)len);
            if (!ok)
                tc.Error(this, cat("constant ", cv.uns ? cat((uint64_t)cv.ival) : cat(cv.ival),
                                   " is out of range for ", tc.TypeStr(tt), " (",
                                   tt->ix->arr->name, " has length ", len, ", §3.11)"));
            if (!FitsIntStorage(cv.ival, cv.uns, tt->intstorage))
                tc.Error(this, cat("constant ", cv.uns ? cat((uint64_t)cv.ival) : cat(cv.ival),
                                   " does not fit in ", IntStorageName(tt->intstorage),
                                   " for ", tc.TypeStr(tt), " (§3.11)"));
        }
        return v;
    }
    tc.NoteCast(this, raw, cv, v);
    return v;
}

inline Val RangeExpr::Check(TypeCheck &tc, TypeExpr *) {
    tc.Error(this, "range expressions are only valid in for headers");
}

inline Val ConstFor::Check(TypeCheck &tc, TypeExpr *) {
    tc.Error(this, "const for is only valid in statement, constructor initializer or match arm lists");
}

inline Val ConstIf::Check(TypeCheck &tc, TypeExpr *) {
    tc.Error(this, "const if is only valid in statement, constructor initializer or match arm lists");
}

inline Val ConstAssert::Check(TypeCheck &tc, TypeExpr *) {
    tc.Error(this, "const assert is only valid as a statement");
}

inline Val ConstQuery::Check(TypeCheck &tc, TypeExpr *) {
    tc.Error(this, cat(query == Q_SAME ? "same" : query == Q_HOLDS_LINEAR ? "holds_linear"
                                                                       : "has_default",
                       " is only valid in a const if or const assert condition"));
}

inline Val Block::Check(TypeCheck &tc, TypeExpr *expected) {
    // On joinpath the construct that started it makes the copy (CheckJoin).
    auto onjoin = tc.joinpath == this;
    auto v = tc.CheckBlockVal(this, expected, true);
    return tc.VoidIfBottom(onjoin ? v : tc.TempCopy(v));
}

inline Val IfExpr::Check(TypeCheck &tc, TypeExpr *expected) {
    return tc.VoidIfBottom(
        tc.CheckJoin(this, expected, [&](TypeExpr *e) { return tc.CheckIf(this, e, true); }));
}

inline Val MatchExpr::Check(TypeCheck &tc, TypeExpr *expected) {
    return tc.VoidIfBottom(
        tc.CheckJoin(this, expected, [&](TypeExpr *e) { return tc.CheckMatch(this, e, true); }));
}

inline Val EarlyBlock::Check(TypeCheck &tc, TypeExpr *expected) {
    return tc.VoidIfBottom(tc.CheckJoin(
        this, expected, [&](TypeExpr *e) { return tc.CheckEarlyBlock(this, e, true); }));
}

inline Val While::Check(TypeCheck &tc, TypeExpr *) {
    tc.CheckWhile(this);
    return tc.VoidVal();
}

inline Val LoopExpr::Check(TypeCheck &tc, TypeExpr *expected) {
    return tc.VoidIfBottom(
        tc.CheckJoin(this, expected, [&](TypeExpr *e) { return tc.CheckLoop(this, e, true); }));
}

inline Val ForLoop::Check(TypeCheck &tc, TypeExpr *) {
    tc.CheckFor(this);
    return tc.VoidVal();
}

inline Val Return::Check(TypeCheck &tc, TypeExpr *) {
    tc.CheckReturn(this);
    return tc.VoidVal();
}

inline Val Break::Check(TypeCheck &tc, TypeExpr *) {
    tc.CheckBreak(this);
    return tc.VoidVal();
}

inline Val Continue::Check(TypeCheck &tc, TypeExpr *) {
    tc.CheckContinue(this);
    return tc.VoidVal();
}

inline Val Defer::Check(TypeCheck &tc, TypeExpr *) {
    tc.CheckDefer(this);
    return tc.VoidVal();
}

inline Val Yield::Check(TypeCheck &tc, TypeExpr *) { return tc.CheckYield(this); }

inline Val FunVal::Check(TypeCheck &tc, TypeExpr *) {
    tc.Error(this, "function values can only be passed to calls (§7.6)");
}

inline Val VarDecl::Check(TypeCheck &tc, TypeExpr *) {
    tc.Error(this, "a declaration is a statement, not a value");
}

inline Val Assign::Check(TypeCheck &tc, TypeExpr *) {
    tc.Error(this, "an assignment is a statement, not a value");
}

inline Val IncDec::Check(TypeCheck &tc, TypeExpr *) {
    tc.Error(this, "an increment is a statement, not a value");
}

inline Val FnDecl::Check(TypeCheck &tc, TypeExpr *) {
    tc.Error(this, "a declaration is a statement, not a value");
}

inline Val StructDecl::Check(TypeCheck &tc, TypeExpr *) {
    tc.Error(this, "a declaration is a statement, not a value");
}

inline Val EnumDecl::Check(TypeCheck &tc, TypeExpr *) {
    tc.Error(this, "a declaration is a statement, not a value");
}

inline Val AliasDecl::Check(TypeCheck &tc, TypeExpr *) {
    tc.Error(this, "a declaration is a statement, not a value");
}

inline Val CapDecl::Check(TypeCheck &tc, TypeExpr *) {
    tc.Error(this, "a declaration is a statement, not a value");
}

inline Val InlineBlock::Check(TypeCheck &tc, TypeExpr *) {
    tc.Error(this, "internal: optimizer node reached the typechecker");
}

}  // namespace goose
