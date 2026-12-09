// Goose compiler — code generation for coroutines (definitions of CodeGen
// members, codegen.h; docs/design/coroutines.md 4.12).
//
// A coroutine's resume function is one C function: the parameters are read
// out of the frame, a switch on the frame's tag jumps to the label after
// the yield the body is suspended at, and the body runs from there. A yield
// stores the locals that live across it into their slots of the frame
// (Yield::kept, assignments the checker made), stores the tag, and returns
// the yielded value and true; the label follows, where the next resume
// loads the same locals back. Between two yields every local is a C local
// of the function, so nothing but a yield and a resume touches the frame.
//
// What makes the jump into the middle of the body sound is that nothing of
// the activation but those locals is live at a yield: no data stack (R1,
// R2: NoStackAcrossYield asserts it), no value a statement has evaluated
// and not used (R8), and none of the C locals the backend keeps for a loop,
// which is why a `for` whose body yields counts in variables of its own
// (GenCoroFor), a loop that yields hoists no view and no divisor, and a
// resume function caches no stack top and aliases no reference.
#pragma once

namespace goose {

// The tag of the frame being run, as a C lvalue.
inline string CodeGen::CoroTagLv() {
    auto lv = VarLoc(curspec->params[0]);
    DerefLoc(lv);
    auto si = SI(lv.t);
    lv = FieldLocAt(lv, (int)si->st->fields.size() - 1);
    return FieldLocAt(lv, 0).s;
}

// A suspended coroutine keeps no data stack, so none of the scopes open at
// a yield may hold one, nor a defer to run at its exit: the checker rejects
// every shape that would (TypeCheck::CheckSuspension), and one here is a
// gap in it, never a program's to work around.
inline void CodeGen::NoStackAcrossYield(Line ln) {
    for (auto &s : cscopes)
        if (!s.saves.empty() || !s.defers.empty())
            Fail(ln, cat("internal: coro fn ", curspec->sf->name, " holds a data stack or a "
                         "defer across a yield (coroutines.md R1, R2, R5)"));
}

// Where a resume function's body begins, past the parameters' loads: the
// switch that continues it where it was suspended, written once the yields
// are all known (EmitSpec).
inline void CodeGen::MarkCoroEntry() {
    corotag = CoroTagLv();
    L(COROMARK);
}

inline string CodeGen::CoroEntry(FnSpec *sp) {
    string s;
    auto loc = LocArgs(sp->sf->line);
    Append(s, "    switch (", corotag, ") {\n");
    Append(s, "        case ", (int)CORO_TAG_NEW, ": break;\n");
    for (size_t i = 0; i < corolabels.size(); i++)
        Append(s, "        case ", (int)CORO_TAG_YIELD + (int)i, ": goto ", corolabels[i], ";\n");
    Append(s, "        case ", (int)CORO_TAG_DONE, ": gs_abort(GS_E_CORODONE, ", loc, ");\n");
    Append(s, "        default: gs_abort(GS_E_COROSTATE, ", loc, ");\n    }\n");
    // A debug build marks the frame as running, which a resume from inside
    // its own body then finds (4.10).
    Append(s, "#if GS_DEBUG\n    ", corotag, " = ", (int)CORO_TAG_RUNNING, ";\n#endif\n");
    return s;
}

// `yield`: the value into the function's first result, the locals that live
// across it into the frame, the tag, and the return; then the label a
// resume jumps to, and the same locals out of the frame again. Returns the
// C expression of the yield's value, the resume value, or "" for none.
inline string CodeGen::GenYield(Yield *y) {
    auto sp = curspec;
    if (!sp || !sp->sf->coro) Fail(y->line, "internal: yield outside a resume function");
    auto &si = *curinfo;
    auto nrets = sp->rets.size();
    string retv;
    if (y->val) {
        auto rt = sp->rets[0];
        auto tv = T();
        FixedLocal(rt, tv);
        GenAny(y->val, Dst { DK_LVALUE, tv, rt });
        if (si.cret == 0) retv = tv;
        else L("*gs_r0 = ", tv, ";");
    }
    for (auto &k : y->kept) GenStmt(k.store);
    auto lbl = Lbl();
    L(corotag, " = ", (int)CORO_TAG_YIELD + (int)corolabels.size(), ";");
    corolabels.push_back(lbl);
    if (si.cret == (int)nrets - 1) retv = "1";
    else L("*gs_r", nrets - 1, " = 1;");
    NoStackAcrossYield(y->line);
    Epilogue(retv);
    L(lbl, ":;");
    termjump = false;
    for (auto &k : y->kept) {
        if (!k.load) continue;
        auto lv = VarLoc(k.var);
        GenAny(k.load, Dst { DK_LVALUE, lv.s, k.var->type });
    }
    if (!y->resumed) return "";
    auto rx = VarLoc(y->resumed).s;
    if (y->accepts.empty()) return rx;
    // The answers this yield accepts: any other aborts here, in the resume
    // that passed it.
    auto ei = EIOf(y->resumed->type);
    string other;
    for (auto v : y->accepts)
        Append(other, other.empty() ? "" : " && ", rx, ".tag != ",
               TagConst(ei, ei->en->VariantIndex(v)));
    L("if (", other, ") gs_abort(GS_E_COROANSWER, ", LocArgs(y->line), ");");
    if (y->accepts.size() != 1) return rx;
    // One variant: the value is its payload.
    auto v = y->accepts[0];
    if (!EmptyLayout(v->fields)) return cat(rx, ".u.v_", Sanitize(v->name));
    auto tv = T();
    FixedLocal(y->exprtype, tv, "{0}");
    return tv;
}

// A coroutine's `return`: the results and the `var` parameters into the
// frame, the tag that says it is finished, and the yield type's zero value
// and false to the resume.
inline void CodeGen::GenCoroFinish(Return *r) {
    auto sp = curspec;
    auto &si = *curinfo;
    for (auto s : r->stores) GenStmt(s);
    L(corotag, " = ", (int)CORO_TAG_DONE, ";");
    string retv;
    for (size_t i = 0; i < sp->rets.size(); i++) {
        if ((int)i == si.cret) {
            retv = T();
            L(CT(sp->rets[i]), " ", retv, " = {0};");
        } else {
            L("GS_MEMZERO(gs_r", i, ", sizeof(*gs_r", i, "));");
        }
    }
    Epilogue(retv);
}

// A `for` whose body yields (ForLoop::suspends): what the loop counts with
// is the variables the checker gave it (coroctr, coroend), which the yields
// keep in the frame with the binders, and a sequence is found again where
// it lies at every iteration, through the path the loop names.
inline void CodeGen::GenCoroFor(ForLoop *fl) {
    auto d = Dst {};
    auto vdef = fl->vdef, idxdef = fl->idxdef;
    auto iv = LocalName(vdef);
    auto ix = idxdef ? LocalName(idxdef) : "";
    auto c = LocalName(fl->coroctr);
    FixedLocal(fl->coroctr->type, c);
    if (fl->iterkind == IK_RANGE || fl->iterkind == IK_COUNT) {
        auto r = Is<RangeExpr>(fl->iter);
        auto e = LocalName(fl->coroend);
        FixedLocal(fl->coroend->type, e);
        if (r) {
            auto lo = GenX(r->lo);
            L(c, " = ", lo, ";");
        } else {
            L(c, " = 0;");
        }
        auto hi = GenX(r ? r->hi : fl->iter);
        L(e, " = ", hi, ";");
        if (!ix.empty()) {
            FixedLocal(idxdef->type, ix);
            L(ix, " = 0;");
        }
        auto vct = CT(vdef->type);
        GenLoopBody([&]() { L(vct, " ", iv, " = (", vct, ")", c, ";"); }, fl->body, d,
                    cat("for (; ", c, " < ", e, "; ", c, "++", ix.empty() ? "" : cat(", ", ix, "++"),
                        ") {"),
                    nullptr, 0, { vdef, idxdef });
        return;
    }
    auto lv = GenLoc(fl->iter);
    if (lv.t->kind == TY_REF) DerefLoc(lv);
    L(c, " = 0;");
    auto et = vdef->type;
    GenLoopBody([&]() {
        // The length and the elements where they are now.
        auto v = ArrayView(lv);
        auto si = (int)cscopes.size() - 1;
        L("if (", c, " >= (", v.len, ")) goto ", cscopes[si].brklbl, ";");
        cscopes[si].usedbrk = true;
        if (idxdef) L(CT(idxdef->type), " ", ix, " = (", CT(idxdef->type), ")", c, ";");
        auto elem = v.typedelems ? cat(v.elems, "[", c, "]")
                                 : cat("(*(", CT(v.elem), " *)((", v.elems, ") + ", c, " * ",
                                       FixedSize(v.elem), "))");
        auto held = v.elem->kind == TY_REF;
        if (!vdef->copybind && !held) {
            L(CT(et), " ", iv, " = &", elem, ";");
        } else if (IsRelRef(v.elem)) {
            // As ForLoop::CgStmt: the binding is the decoded pointer.
            auto fa = T();
            L("uint8_t *", fa, " = (uint8_t *)&", elem, ";");
            auto off = T();
            L("int64_t ", off, " = (int64_t)*(", RelCT(v.elem), " *)(", fa, ");");
            auto target = cat("(", CT(et), ")(", RelOrigin(v.elem, fa), " + ", off, ")");
            if (v.elem->ref->optional) L(CT(et), " ", iv, " = ", off, " ? ", target, " : NULL;");
            else L(CT(et), " ", iv, " = ", target, ";");
        } else {
            FixedLocal(et, iv, elem, true);
            vnames[vdef] = iv;
        }
    }, fl->body, d, cat("for (;; ", c, "++) {"), nullptr, 0, { vdef, idxdef });
}

}  // namespace goose
