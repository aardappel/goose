// Goose compiler — the dump pass: regenerates parseable-looking source from the
// AST. This is the parser's test output; all Dump overrides live together here.
#pragma once

namespace goose {

// Four spaces per level, up to the formatter's 256-column display cap (#250):
// a dump of deeply nested source otherwise writes O(depth^2) spaces, and the
// formatter's self-check dumps both its input and its output.
constexpr int DUMPINDENTMAX = 256 / 4;
inline void Indent(string &s, int ind) {
    s.append((size_t)min(ind, DUMPINDENTMAX) * 4, ' ');
}
inline void NL(string &s, int ind) { s += '\n'; Indent(s, ind); }

inline void EscapeString(string &s, string_view v, char quote) {
    s += quote;
    for (size_t i = 0; i < v.size(); i++) {
        auto c = v[i];
        switch (c) {
            case '\n': s += "\\n"; break;
            case '\t': s += "\\t"; break;
            case '\r': s += "\\r"; break;
            case 0:    s += "\\0"; break;
            case '\\': s += "\\\\"; break;
            case '"':  s += "\\\""; break;
            case '\'': s += "\\\'"; break;
            default:
                // A literal can contain arbitrary bytes, but its dumped
                // source must be UTF-8. Keep complete characters readable.
                if ((uint8_t)c >= 0x80) {
                    auto seq = Utf8CharAt(v.data() + i, v.data() + v.size());
                    if (!seq.empty()) {
                        s += seq;
                        i += seq.size() - 1;
                        break;
                    }
                }
                if ((uint8_t)c < 32 || (uint8_t)c >= 127) {
                    char buf[8];
                    snprintf(buf, sizeof(buf), "\\x%02x", (uint8_t)c);
                    s += buf;
                } else {
                    s += c;
                }
        }
    }
    s += quote;
}

inline void DumpGenerics(string &s, const vector<GenericParam> &generics) {
    if (generics.empty()) return;
    s += "<";
    for (size_t i = 0; i < generics.size(); i++) {
        if (i) s += ", ";
        if (generics[i].integer) s += "i64 ";
        s += generics[i].name;
        if (generics[i].bound) { s += ": "; generics[i].bound->Dump(s); }
    }
    s += ">";
}

inline void TypeExpr::Dump(string &s, size_t limit) const {
    // A type shares its parts, so its text can be exponentially longer than
    // the type itself: each round of a runaway polymorphic recursion (§7.8)
    // may double it.
    if (s.size() >= limit) return;
    // `const` binds to the first reference or slice of the chain, else to
    // the whole type, so a base needs parens when it is const itself or when
    // this node is const and the base has a reference or slice the `const`
    // would otherwise reach first: `(const i64[3])&`, `const (u8[:])&`,
    // `const (u8[:])[3]`. A fn type base needs them to re-parse at all.
    auto chainhasrs = [](const TypeExpr *p) {
        for (; p; p = p->kind == TY_ARRAY ? p->arr->sub : nullptr)
            if (IsRefOrSlice(p)) return true;
        return false;
    };
    // `linear` binds as `const` does, and is written before it.
    if (lq) s += "linear ";
    if (cq) s += "const ";
    auto SubDump = [&](const TypeExpr *inner) {
        // An index type takes no postfix of its own: `(u32 in a)[>..]`.
        auto parens = inner->kind == TY_FN || inner->cq || inner->lq || inner->ix ||
                      ((cq || lq) && chainhasrs(inner));
        if (parens) s += "(";
        inner->Dump(s, limit);
        if (parens) s += ")";
    };
    auto ArgsDump = [&](const vector<TypeExpr *> &ts) {
        if (ts.empty()) return;
        s += "<";
        for (size_t i = 0; i < ts.size(); i++) {
            if (i) s += ", ";
            ts[i]->Dump(s, limit);
        }
        s += ">";
    };
    switch (kind) {
        case TY_INT:
            s += IntStorageName(intstorage);
            if (ix) Append(s, ix->upto ? " upto " : ix->opt ? " in? " : " in ", ix->name);
            break;
        case TY_CONSTARG: Append(s, constarg); break;
        case TY_FLT:  s += FltStorageName(fltstorage); break;
        case TY_BOOL: s += "bool"; break;
        case TY_STRUCT: s += struc->st->qname; ArgsDump(struc->args); break;
        case TY_ENUM:
            s += enu->en->qname;
            ArgsDump(enu->args);
            if (enu->varmode) s += "..";
            break;
        case TY_GENERIC:
        case TY_UNRESOLVED:
            s += named->name;
            ArgsDump(named->args);
            if (named->varmode) s += "..";
            break;
        case TY_FN:
            s += "fn";
            if (fn->has_sig) {
                s += "(";
                for (size_t i = 0; i < fn->args.size(); i++) {
                    if (i) s += ", ";
                    fn->args[i]->Dump(s, limit);
                }
                s += ")";
                if (!fn->rets.empty()) {
                    s += " -> ";
                    if (fn->rets.size() > 1) s += "(";
                    for (size_t i = 0; i < fn->rets.size(); i++) {
                        if (i) s += ", ";
                        fn->rets[i]->Dump(s, limit);
                    }
                    if (fn->rets.size() > 1) s += ")";
                }
            }
            break;
        case TY_ARRAY:
            SubDump(arr->sub);
            switch (arr->akind) {
                case A_FIXED:
                    s += "[";
                    // Types the checker synthesizes (array literals) carry
                    // only the evaluated size.
                    if (arr->sizeexpr) arr->sizeexpr->Dump(s, 0);
                    else s += std::to_string(arr->size);
                    s += "]";
                    break;
                case A_VAR:
                    s += "[";
                    if (arr->lenstorage >= 0) s += IntStorageName(arr->lenstorage);
                    s += "]";
                    break;
                case A_LIMITED:
                    s += "[..";
                    if (arr->sizeexpr) arr->sizeexpr->Dump(s, 0);
                    s += "]";
                    break;
                case A_GROW:       s += "[>..]";  break;
                case A_GROWSHRINK: s += "[>..<]"; break;
            }
            break;
        case TY_SLICE: SubDump(sub); s += "[:]"; break;
        case TY_REF:
            SubDump(ref->sub);
            // Adjacent reference suffixes would lex as the logical and operator.
            if (ref->lenstorage >= 0 || !ref->optional)
                s += !s.empty() && s.back() == '&' ? " &" : "&";
            if (ref->lenstorage >= 0) {
                Append(s, "<", IntStorageName(ref->lenstorage));
                if (!ref->poolname.empty()) Append(s, " in ", ref->poolname);
                s += ">";
            }
            if (ref->optional) s += "?";
            break;
        case TY_VARIANT:
            SubDump(var->adt);
            s += ".";
            s += var->name;
            break;
        case TY_VOID: s += "void"; break;
    }
}

// True for nodes that end in a block and therefore need no ';' as a statement.
// The block `a, b = f();` parses to (Parser::ParseMultiAssign), while it
// still has that shape: the results' declaration, then one assignment of
// each.
inline const VarDecl *MultiAssignOf(const Block *b) {
    auto vd = b->stmts.empty() ? nullptr : Is<VarDecl>(b->stmts[0]);
    if (!vd || !vd->results || b->tail || vd->inits.size() != 1 ||
        b->stmts.size() != vd->names.size() + 1)
        return nullptr;
    for (size_t i = 1; i < b->stmts.size(); i++) {
        auto a = Is<Assign>(b->stmts[i]);
        if (!a || a->op != T_ASSIGN) return nullptr;
    }
    return vd;
}

inline bool EndsInBlock(const Node *n) {
    if (auto b = Is<Block>(n); b && MultiAssignOf(b)) return false;
    if (Is<IfExpr>(n) || Is<MatchExpr>(n) || Is<EarlyBlock>(n) || Is<While>(n) ||
        Is<LoopExpr>(n) || Is<ForLoop>(n) || Is<FnDecl>(n) || Is<Block>(n) ||
        Is<InlineBlock>(n) || Is<ConstFor>(n) || Is<ConstIf>(n) || Is<Defer>(n)) return true;
    if (auto c = Is<Call>(n)) return c->trailing != nullptr;
    return false;
}

// Set while a diagnostic prints an expression (TypeCheck::ExprStr), which then
// reads as the user wrote it: an lvalue the checker bound by reference (§4.1)
// prints without the `&` it inserted, an integer it converted to a float
// (§6.3) without the conversion. --dump and --specs print every node.
inline thread_local bool dumpwritten = false;

// The node that prints for n, which is also the one an operand is grouped by:
// a receiver bound by reference prints as c.f(), not (c).f().
inline const Node *Written(const Node *n) {
    if (!dumpwritten) return n;
    if (auto a = Is<AsCast>(n); a && a->implicit) return Written(a->child);
    auto u = Is<Unary>(n);
    return u && u->synth ? u->child : n;
}

// Control expressions need their own parens as operands (§2); the outer
// parens around a binary expression or cast do not group either operand.
// A postfix receiver additionally groups unary expressions so (-x).f()
// keeps its meaning, and literals: 0x10.double() lexes as a malformed hex
// float, and a constant the optimizer folds for --specs can be negative.
// Struct literals need grouping in scrutinee contexts.
inline void DumpOperand(string &s, const Node *n, int ind, bool postfix = false) {
    n = Written(n);
    auto parens = EndsInBlock(n) || Is<StructLit>(n) ||
                  Is<Return>(n) || Is<Break>(n) || Is<Continue>(n) || Is<Yield>(n) ||
                  (postfix && (Is<Unary>(n) || Is<IntLit>(n) || Is<FltLit>(n)));
    if (parens) s += "(";
    n->Dump(s, ind);
    if (parens) s += ")";
}

// The statements and tail of a block, one per line, through the closing
// brace; Block and FunVal share the shape. The first `skip` statements are
// left out.
inline void DumpBlockBody(string &s, const Block *b, int ind, size_t skip = 0) {
    for (auto st : b->stmts) {
        if (skip) { skip--; continue; }
        NL(s, ind + 1);
        st->Dump(s, ind + 1);
        // A final expression statement needs its semicolon even after a
        // closing brace: without it the expression supplies the block's value.
        if (!EndsInBlock(st) || (!b->tail && st == b->stmts.back() && !Is<FnDecl>(st) &&
                                 !Is<ConstFor>(st) && !Is<ConstIf>(st) && !Is<Defer>(st)))
            s += ";";
    }
    if (b->tail) {
        NL(s, ind + 1);
        b->tail->Dump(s, ind + 1);
    }
    NL(s, ind);
    s += "}";
}

inline void Block::Dump(string &s, int ind) const {
    if (auto vd = MultiAssignOf(this)) {
        for (size_t i = 1; i < stmts.size(); i++) {
            if (i > 1) s += ", ";
            Is<Assign>(stmts[i])->lval->Dump(s, ind);
        }
        s += " = ";
        vd->inits[0]->Dump(s, ind);
        return;
    }
    s += "{";
    DumpBlockBody(s, this, ind);
}

inline void IntLit::Dump(string &s, int) const {
    if (!text.empty()) s += text;
    else if (uns) Append(s, (uint64_t)val);
    else Append(s, val);
}

inline void FltLit::Dump(string &s, int) const {
    if (!text.empty()) { s += text; return; }
    CatOne(s, val);
}

inline void BoolLit::Dump(string &s, int) const { s += val ? "true" : "false"; }
inline void StrLit::Dump(string &s, int) const { EscapeString(s, val, '"'); }
inline void Ident::Dump(string &s, int) const { s += name; }

// Dumps an expression immediately followed by `,` (a match arm, or a non-final
// list element): `return` would read the comma as another return value, and a
// valueless `return` needs a terminator. A `break` can itself end in a
// valueless jump, as in `break return`.
inline void DumpBeforeComma(const Node *n, string &s, int ind) {
    auto ret = Is<Return>(n);
    if (Is<Break>(n) || (ret && ret->vals.empty() && ret->from.empty())) {
        s += "{";
        NL(s, ind + 1);
        n->Dump(s, ind + 1);
        s += ";";
        NL(s, ind);
        s += "}";
    } else if (ret) {
        s += "(";
        n->Dump(s, ind);
        s += ")";
    } else {
        n->Dump(s, ind);
    }
}

inline void ArrayLit::Dump(string &s, int ind) const {
    s += "[";
    if (capexpr) {
        s += "..";
        capexpr->Dump(s, ind);
        s += "]";
        return;
    }
    if (fillval) {
        fillval->Dump(s, ind);
        s += "; ";
        fillcount->Dump(s, ind);
    } else {
        for (size_t i = 0; i < elems.size(); i++) {
            if (i) s += ", ";
            if (i + 1 < elems.size()) DumpBeforeComma(elems[i], s, ind);
            else elems[i]->Dump(s, ind);
        }
    }
    s += "]";
}

inline void StructLit::Dump(string &s, int ind) const {
    type->Dump(s);
    s += " { ";
    for (size_t i = 0; i < inits.size(); i++) {
        if (i) s += ", ";
        if (!inits[i].name.empty()) Append(s, inits[i].name, ": ");
        if (i + 1 < inits.size() || defaultall) DumpBeforeComma(inits[i].val, s, ind);
        else inits[i].val->Dump(s, ind);
    }
    if (defaultall) s += inits.empty() ? ".." : ", ..";
    s += inits.empty() && !defaultall ? "}" : " }";
}

inline void DumpArms(string &s, const vector<MatchArm> &arms, int ind);
inline void DumpFragments(string &s, int ind, const Block *body, bool armfragments,
                          const vector<MatchArm> &arms, const vector<FieldInit> &inits);

inline void ConstFor::Dump(string &s, int ind) const {
    s += "const for <";
    for (size_t i = 0; i < names.size(); i++) {
        if (i) s += ", ";
        s += names[i];
    }
    s += "> in ";
    if (source == ES_CONSTANTS) {
        s += "[";
        for (size_t i = 0; i < constants.size(); i++) {
            if (i) s += ", ";
            constants[i]->Dump(s, ind);
        }
        s += "]";
    } else {
        s += source == ES_FIELDS ? "fields<" : source == ES_VARIANTS ? "variants<" : "types<";
        for (size_t i = 0; i < types.size(); i++) {
            if (i) s += ", ";
            types[i]->Dump(s);
        }
        s += ">";
    }
    s += " ";
    DumpFragments(s, ind, body, armfragments, arms, inits);
}

// An expansion's fragments: a statement block, or a brace-delimited list of
// arms or of initializer entries.
inline void DumpFragments(string &s, int ind, const Block *body, bool armfragments,
                          const vector<MatchArm> &arms, const vector<FieldInit> &inits) {
    if (body) body->Dump(s, ind);
    else if (armfragments) {
        s += "{";
        DumpArms(s, arms, ind);
        s += "}";
    } else {
        s += "{";
        for (auto &fi : inits) {
            NL(s, ind + 1);
            if (!fi.name.empty()) Append(s, fi.name, ": ");
            DumpBeforeComma(fi.val, s, ind + 1);
            s += ",";
        }
        NL(s, ind);
        s += "}";
    }
}

inline void ConstAssert::Dump(string &s, int ind) const {
    s += "const assert ";
    DumpOperand(s, cond, ind);
    s += ", ";
    msg->Dump(s, ind);
}

inline void ConstQuery::Dump(string &s, int) const {
    if (query == Q_SAME) {
        s += "same<";
        types[0]->Dump(s);
        s += ", ";
        types[1]->Dump(s);
    } else if (query == Q_HOLDS_LINEAR) {
        s += "holds_linear<";
        types[0]->Dump(s);
    } else {
        Append(s, "has_default<", name);
    }
    s += ">";
}

inline void ConstIf::Dump(string &s, int ind) const {
    for (auto &br : branches) {
        if (&br != &branches[0]) s += " else ";
        if (br.cond) {
            s += "const if ";
            DumpOperand(s, br.cond, ind);
            s += " ";
        }
        DumpFragments(s, ind, br.body, armfragments, br.arms, br.inits);
    }
}

inline void Unary::Dump(string &s, int ind) const {
    if (Written(this) != this) {
        child->Dump(s, ind);
        return;
    }
    s += TName(op);
    // Parens around a nested unary keep e.g. - -x from dumping as the -- token.
    DumpOperand(s, child, ind, true);
}

inline void Binary::Dump(string &s, int ind) const {
    // Fully parenthesized: dumps double as a precedence test.
    s += "(";
    DumpOperand(s, left, ind);
    Append(s, " ", TName(op), " ");
    DumpOperand(s, right, ind);
    s += ")";
}

inline void Dot::Dump(string &s, int ind) const {
    if (enumtype) enumtype->Dump(s);
    else DumpOperand(s, obj, ind, true);
    Append(s, ".", name);
}

inline void Call::Dump(string &s, int ind) const {
    DumpOperand(s, callee, ind, true);
    if (!tyargs.empty()) {
        s += "<";
        for (size_t i = 0; i < tyargs.size(); i++) {
            if (i) s += ", ";
            tyargs[i]->Dump(s);
        }
        s += ">";
    }
    s += "(";
    vector<Node *> shown;
    for (size_t i = 0; i < args.size(); i++) {
        if (dumpwritten && IsDefaultArg(i)) continue;
        shown.push_back(args[i]);
    }
    for (size_t i = 0; i < shown.size(); i++) {
        if (i) s += ", ";
        if (i + 1 < shown.size()) DumpBeforeComma(shown[i], s, ind);
        else shown[i]->Dump(s, ind);
    }
    s += ")";
    if (trailing) {
        s += " ";
        trailing->Dump(s, ind);
    }
}

inline void Index::Dump(string &s, int ind) const {
    DumpOperand(s, obj, ind, true);
    s += "[";
    idx->Dump(s, ind);
    s += "]";
}

inline void SliceExpr::Dump(string &s, int ind) const {
    DumpOperand(s, obj, ind, true);
    s += "[";
    if (lo) {
        if (lo_from_end) s += "^";
        lo->Dump(s, ind);
    }
    s += "..";
    if (hi) {
        if (hi_from_end) s += "^";
        hi->Dump(s, ind);
    }
    s += "]";
}

inline void AsCast::Dump(string &s, int ind) const {
    if (Written(this) != this) {
        child->Dump(s, ind);
        return;
    }
    s += "(";
    DumpOperand(s, child, ind, true);
    s += unchecked ? " as! " : " as ";
    type->Dump(s);
    s += ")";
}

inline void NullLit::Dump(string &s, int) const { s += "null"; }

inline void SelfRef::Dump(string &s, int) const { s += "self"; }

inline void RangeExpr::Dump(string &s, int ind) const {
    DumpOperand(s, lo, ind);
    s += "..";
    DumpOperand(s, hi, ind);
}

inline void IfExpr::Dump(string &s, int ind) const {
    s += "if ";
    DumpOperand(s, cond, ind);
    s += " ";
    thenb->Dump(s, ind);
    if (elseb) {
        s += " else ";
        elseb->Dump(s, ind);
    }
}

// A match's arms, each on a line of its own at ind + 1, then the closing
// brace's line at ind: `pattern => expr,`, or a `const for` or `const if`
// of arms.
inline void DumpArms(string &s, const vector<MatchArm> &arms, int ind) {
    for (auto &arm : arms) {
        NL(s, ind + 1);
        if (arm.expansion) {
            arm.expansion->Dump(s, ind + 1);
            s += ",";
            continue;
        }
        if (arm.pat.kind == P_WILDCARD) s += "_";
        for (auto &pi : arm.pat.items) {
            if (&pi != &arm.pat.items[0]) s += ", ";
            pi.lo->Dump(s, ind);
            if (pi.hi) {
                s += "..";
                pi.hi->Dump(s, ind);
            }
        }
        if (!arm.pat.binder.empty()) Append(s, arm.pat.byref ? " &" : " ", arm.pat.binder);
        s += " => ";
        DumpBeforeComma(arm.body, s, ind + 1);
        s += ",";
    }
    NL(s, ind);
}

inline void MatchExpr::Dump(string &s, int ind) const {
    s += "match ";
    DumpOperand(s, scrutinee, ind);
    s += " {";
    DumpArms(s, arms, ind);
    s += "}";
}

inline void EarlyBlock::Dump(string &s, int ind) const {
    s += "block ";
    body->Dump(s, ind);
}

inline void While::Dump(string &s, int ind) const {
    s += "while ";
    DumpOperand(s, cond, ind);
    s += " ";
    body->Dump(s, ind);
}

inline void LoopExpr::Dump(string &s, int ind) const {
    s += "loop ";
    body->Dump(s, ind);
}

inline void ForLoop::Dump(string &s, int ind) const {
    if (par & PF_PAR) s += "par ";
    if (par & PF_SIMD) s += "simd ";
    s += "for ";
    if (byref) s += "&";
    s += var;
    // The loop's own `in` follows a binder's type, so an index type there
    // takes parentheses.
    auto binder = [&](TypeExpr *t) {
        s += ": ";
        if (t->ix) s += "(";
        t->Dump(s);
        if (t->ix) s += ")";
    };
    if (vartype) binder(vartype);
    if (!idxvar.empty()) Append(s, ", ", idxvar);
    if (idxtype) binder(idxtype);
    s += " in ";
    DumpOperand(s, iter, ind);
    s += " ";
    body->Dump(s, ind);
}

inline void Return::Dump(string &s, int ind) const {
    s += "return";
    for (size_t i = 0; i < vals.size(); i++) {
        s += i ? ", " : " ";
        auto start = s.size();
        vals[i]->Dump(s, ind);
        // At the start of the first value, `from::name` reads as a return
        // target, as does `from` followed by the target's own `from`.
        auto value = string_view(s).substr(start);
        if (!i && (value.substr(0, 6) == "from::" ||
                   (vals.size() == 1 && !from.empty() && value == "from"))) {
            s.insert(start, "(");
            s += ")";
        }
    }
    if (!from.empty()) Append(s, " from ", from);
}

inline void Break::Dump(string &s, int ind) const {
    s += "break";
    if (val) {
        s += " ";
        // A return would read a following comma, such as a match arm's, as
        // another of its values. A valueless one has no parenthesized form.
        auto ret = Is<Return>(val);
        auto parens = ret && !(ret->vals.empty() && ret->from.empty());
        if (parens) s += "(";
        val->Dump(s, ind);
        if (parens) s += ")";
    }
}

inline void Continue::Dump(string &s, int) const { s += "continue"; }

// Whether a conversion stands in a yield's value outside every bracket of it,
// where it would read back as the yield's own `as` (Parser::ParseYield).
inline bool BareAs(const Node *n) {
    n = Written(n);
    if (Is<AsCast>(n)) return true;
    if (auto b = Is<Binary>(n)) return BareAs(b->left) || BareAs(b->right);
    if (auto u = Is<Unary>(n)) return BareAs(u->child);
    if (auto d = Is<Dot>(n)) return BareAs(d->obj);
    if (auto ix = Is<Index>(n)) return BareAs(ix->obj);
    if (auto se = Is<SliceExpr>(n)) return BareAs(se->obj);
    if (auto c = Is<Call>(n)) return BareAs(c->callee);
    return false;
}

inline void Yield::Dump(string &s, int ind) const {
    s += "yield";
    if (val) {
        s += " ";
        auto parens = BareAs(val) || Is<Yield>(val);
        if (parens) s += "(";
        val->Dump(s, ind);
        if (parens) s += ")";
    }
    if (!hasas) return;
    s += " as ";
    if (as.size() != 1) s += "(";
    for (size_t i = 0; i < as.size(); i++) Append(s, i ? ", " : "", as[i].first);
    if (as.size() != 1) s += ")";
}

// Only a subset of statements may follow `defer` without braces.
inline void Defer::Dump(string &s, int ind) const {
    s += "defer ";
    body->Dump(s, ind);
}

// Optimizer output only (--specs); this form does not reparse.
inline void InlineBlock::Dump(string &s, int ind) const {
    Append(s, "inline ", sf->qname, "#", spec->id, " ");
    body->Dump(s, ind);
}

inline void FunVal::Dump(string &s, int ind) const {
    s += "{";
    if (explicit_params) {
        for (size_t i = 0; i < params.size(); i++) {
            s += i ? ", " : " ";
            if (params[i].isvar) s += "var ";
            s += params[i].name;
            if (params[i].type) { s += ": "; params[i].type->Dump(s); }
        }
        s += " =>";
    }
    DumpBlockBody(s, body, ind);
}

inline void VarDecl::Dump(string &s, int ind) const {
    if (reusable) s += reusable == RU_SLICES ? "reusable[] " : "reusable ";
    if (isreduce) s += "reduce ";
    s += isconst ? "const " : isvar ? "var " : "let ";
    // A namespaced global dumps with its qualifier: the dump merges every
    // file into one, so declarations carry their namespace themselves.
    if (isglobal && !ns.empty()) Append(s, ns, "::");
    for (size_t i = 0; i < names.size(); i++) {
        if (i) s += ", ";
        s += names[i];
    }
    if (type) { s += ": "; type->Dump(s); }
    for (size_t i = 0; i < inits.size(); i++) {
        s += i ? ", " : byref ? " .= " : " = ";
        inits[i]->Dump(s, ind);
    }
}

inline void Assign::Dump(string &s, int ind) const {
    lval->Dump(s, ind);
    Append(s, " ", TName(op), " ");
    rhs->Dump(s, ind);
}

inline void IncDec::Dump(string &s, int ind) const {
    lval->Dump(s, ind);
    s += TName(op);
}

inline void DumpFields(string &s, const vector<Field> &fields, int ind) {
    for (auto &f : fields) {
        NL(s, ind + 1);
        if (f.ispad) {
            s += "pad";
            if (f.padsize >= 0) Append(s, " ", f.padsize);
        } else {
            // `let f: const T` is written back as its sugar, `const f: T`.
            auto sugar = f.isconst && f.type->cq;
            if (f.isconst) s += sugar ? "const " : "let ";
            Append(s, f.name, ": ");
            if (sugar) {
                TypeExpr plain = *f.type;
                plain.cq = false;
                plain.Dump(s);
            } else {
                f.type->Dump(s);
            }
            if (f.defaultval) {
                s += " = ";
                f.defaultval->Dump(s, ind + 1);
            }
        }
        s += ",";
    }
}

inline void FnDecl::Dump(string &s, int ind) const {
    if (sf->isdeprecated) {
        s += "deprecated ";
        if (!sf->deprecatemsg.empty()) {
            EscapeString(s, sf->deprecatemsg, '"');
            s += " ";
        }
    }
    if (sf->isexport) {
        s += "export ";
        if (sf->cname != sf->name) { EscapeString(s, sf->cname, '"'); s += " "; }
    }
    if (sf->isextern) {
        // A block's member is written without `extern`, inside the block
        // Ast::Dump prints around the run of them.
        if (sf->dylib.empty()) s += "extern ";
    }
    if (sf->trusted) s += "trusted ";
    if (auto claim = sf->WrittenClaim(); !claim.empty()) s += cat(claim, " ");
    if (sf->issimd) s += "simd ";
    if (sf->isinline) s += "inline ";
    if (sf->isrec) s += "recursive ";
    if (sf->iscoro) s += "coro ";
    if (sf->ispure) s += "pure ";
    s += sf->isthread ? "thread_fn " : "fn ";
    s += sf->isnested ? sf->name : sf->qname;   // See VarDecl::Dump.
    DumpGenerics(s, sf->generics);
    s += "(";
    for (size_t i = 0; i < sf->params.size(); i++) {
        if (i) s += ", ";
        if (sf->params[i].isvar) s += "var ";
        s += sf->params[i].name;
        if (sf->params[i].type) {
            s += sf->params[i].isdistinct ? ": distinct " : ": ";
            sf->params[i].type->Dump(s);
        }
        if (sf->params[i].defaultval) {
            s += " = ";
            sf->params[i].defaultval->Dump(s, ind);
        }
    }
    s += ")";
    if (sf->has_rets) {
        s += " -> ";
        for (size_t i = 0; i < sf->rets.size(); i++) {
            if (i) s += ", ";
            if (auto name = sf->ResultNameOf(i); !name.empty()) Append(s, name, ": ");
            sf->rets[i]->Dump(s);
        }
    }
    if (sf->yieldtype) {
        s += " yield ";
        sf->yieldtype->Dump(s);
    }
    if (sf->resumetype) {
        s += " resume ";
        sf->resumetype->Dump(s);
    }
    if (!sf->caps.empty()) {
        s += " uses {";
        for (size_t i = 0; i < sf->caps.size(); i++) {
            if (i) s += ",";
            Append(s, " ", sf->caps[i].name);
        }
        s += " }";
    }
    if (!sf->provides.empty()) {
        s += " provide {";
        for (size_t i = 0; i < sf->provides.size(); i++) {
            if (i) s += ",";
            Append(s, " ", sf->provides[i].cap, " = ", sf->provides[i].impl);
        }
        s += " }";
    }
    if (sf->clause) {
        s += " requires ";
        DumpOperand(s, sf->clause, ind);
    }
    if (sf->promise) {
        s += " ensures ";
        DumpOperand(s, sf->promise, ind);
    }
    if (sf->isextern) {
        if (sf->cname != sf->name) { s += " = "; EscapeString(s, sf->cname, '"'); }
        s += ";";
        return;
    }
    // The asserts that check the clause are not in the source.
    size_t checks = 0;
    for (auto st : sf->body->stmts) {
        auto c = Is<Call>(st);
        if (!c || !c->req) break;
        checks++;
    }
    s += " {";
    DumpBlockBody(s, sf->body, ind, checks);
}

inline void StructDecl::Dump(string &s, int ind) const {
    if (st->isroot) s += "root ";
    Append(s, "struct ", st->qname);
    DumpGenerics(s, st->generics);
    s += " {";
    DumpFields(s, st->fields, ind);
    NL(s, ind);
    s += "}";
}

inline void EnumDecl::Dump(string &s, int ind) const {
    Append(s, "enum ", en->qname);
    DumpGenerics(s, en->generics);
    s += " {";
    for (auto &v : en->variants) {
        NL(s, ind + 1);
        s += v.name;
        if (v.has_payload) {
            s += " {";
            DumpFields(s, v.fields, ind + 1);
            NL(s, ind + 1);
            s += "}";
        }
        s += ",";
    }
    NL(s, ind);
    s += "}";
}

inline void AliasDecl::Dump(string &s, int ind) const {
    Append(s, "type ", al->qname, " = ");
    al->type->Dump(s);
    if (al->where) {
        s += " where ";
        DumpOperand(s, al->where, ind);
    }
    s += ";";
}

inline void CapDecl::Dump(string &s, int) const {
    Append(s, "cap ", cap->qname, ";");
}

inline void Ast::Dump(string &s) const {
    // The members of an extern block (§7.10) are consecutive declarations
    // with its library, printed back inside the block; two blocks of one
    // library in a row print as one, which declares the same.
    string openlib;
    for (auto d : topdecls) {
        auto fd = Is<FnDecl>(d);
        auto lib = fd && !fd->sf->dylib.empty() ? fd->sf->dylib : string();
        if (!openlib.empty() && lib != openlib) {
            s += "}\n";
            openlib.clear();
        }
        if (!lib.empty() && openlib.empty()) {
            s += "extern ";
            EscapeString(s, lib, '"');
            s += " {\n";
            openlib = lib;
        }
        if (!openlib.empty()) s += "    ";
        d->Dump(s, 0);
        if (Is<VarDecl>(d)) s += ";";  // Globals; other decl kinds self-terminate.
        s += "\n";
    }
    if (!openlib.empty()) s += "}\n";
}

// What --dump-docs prints: the documentation comments (Lexer::doc) of the
// top-level declarations, in source order, and of their fields and
// variants: a line naming each one that has one (`fn add`, `field
// Point.x`, `variant Shape.Circle`), then the comment's lines, each less
// its indentation and indented by four spaces.
inline void DumpDocs(Ast &ast, string &s) {
    auto doc = [&](const string &head, string_view text) {
        if (text.empty()) return;
        Append(s, head, "\n");
        for (size_t pos = 0; pos <= text.size();) {
            auto end = text.find('\n', pos);
            if (end == string_view::npos) end = text.size();
            auto line = text.substr(pos, end - pos);
            if (!line.empty() && line.back() == '\r') line.remove_suffix(1);
            auto first = line.find_first_not_of(" \t");
            Append(s, "    ", first == string_view::npos ? string_view() : line.substr(first),
                   "\n");
            pos = end + 1;
        }
    };
    auto fields = [&](const string &owner, const vector<Field> &fs) {
        for (auto &f : fs)
            if (!f.ispad) doc(cat("field ", owner, ".", f.name), f.doc);
    };
    for (auto d : ast.topdecls) {
        if (auto fd = Is<FnDecl>(d)) {
            doc(cat("fn ", fd->sf->qname), fd->sf->doc);
        } else if (auto sd = Is<StructDecl>(d)) {
            doc(cat("struct ", sd->st->qname), sd->st->doc);
            fields(string(sd->st->qname), sd->st->fields);
        } else if (auto ed = Is<EnumDecl>(d)) {
            doc(cat("enum ", ed->en->qname), ed->en->doc);
            for (auto &v : ed->en->variants) {
                auto name = cat(ed->en->qname, ".", v.name);
                doc(cat("variant ", name), v.doc);
                fields(name, v.fields);
            }
        } else if (auto ad = Is<AliasDecl>(d)) {
            doc(cat("type ", ad->al->qname), ad->al->doc);
        } else if (auto vd = Is<VarDecl>(d)) {
            doc(cat(vd->isconst ? "const " : vd->isvar ? "var " : "let ",
                    ast.QualifiedName(vd->ns, vd->names[0])), vd->doc);
        }
    }
}

}  // namespace goose
