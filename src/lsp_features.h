// Goose compiler — the language server's features (docs/design/
// language_server.md §6), each a request answered from a root's analysis:
// hover, go to definition, references and rename, document and workspace
// symbols, call hierarchy, semantic tokens,
// signature help, inlay hints, folding ranges, selection ranges, completion,
// code lens, and formatting of a document, a range or a line (the editing
// features are lsp_editing.h's). Every one takes the request's params and
// writes its result, or writes nothing and returns false for a null result.
#pragma once

namespace goose {

// Where a request is: the analysis answering for the file, the file's
// index, and the position as a byte offset in its text.
struct Located {
    Analysis *an = nullptr;
    FileIndex *fi = nullptr;
    size_t offset = 0;
};

inline bool Locate(Workspace &ws, const Json &params, Located &loc, bool position = true) {
    auto td = params.Get("textDocument");
    auto uri = JsonStr(td ? td->Get("uri") : nullptr);
    if (uri.empty()) return false;
    int fileidx;
    if (!ws.Locate(PathKey(PathOfUri(uri)), loc.an, fileidx)) return false;
    loc.fi = &loc.an->files[(size_t)fileidx];
    if (position) {
        auto pos = params.Get("position");
        if (!pos) return false;
        loc.offset = loc.fi->text.OffsetOfPosition(JsonInt(pos->Get("line")), JsonInt(pos->Get("character")));
    }
    return true;
}

// --- rendering ---------------------------------------------------------------

inline string TypeText(const TypeExpr *t) {
    string s;
    if (t) t->Dump(s);
    else s = "?";
    return s;
}

inline string GenericsText(const vector<GenericParam> &gs) {
    if (gs.empty()) return {};
    string s = "<";
    for (size_t i = 0; i < gs.size(); i++) {
        if (i) s += ", ";
        if (gs[i].integer) s += "i64 ";
        s += gs[i].name;
        if (gs[i].bound) Append(s, ": ", TypeText(gs[i].bound));
    }
    return s + ">";
}

// A type's declaration as its header line.
inline string DeclDetail(const SStruct *st) {
    return cat(st->isroot ? "root " : "", "struct ", st->qname, GenericsText(st->generics));
}
inline string DeclDetail(const SEnum *en) { return cat("enum ", en->qname, GenericsText(en->generics)); }
inline string DeclDetail(const SAlias *al) { return cat("type ", al->qname, " = ", TypeText(al->type)); }

inline string BuiltinFormHeader(const ParsedBuiltinForm &f) {
    return cat("builtin fn ", f.text);
}

inline const ParsedBuiltinForm *MatchBuiltinForm(const ParsedBuiltinForm (&forms)[2], int nforms, size_t nargs) {
    for (int i = 0; i < nforms; i++) {
        auto &f = forms[i];
        if (nargs >= (size_t)f.minargs && nargs <= (size_t)f.maxargs) return &f;
    }
    return nullptr;
}

inline string BuiltinHeader(const BuiltinDef &b) {
    if (b.flags & BF_PROPERTY) return cat("builtin .", b.name, ": i64");
    ParsedBuiltinForm forms[2];
    int nforms = 0;
    ParseBuiltinForms(BuiltinDocByKind(b.kind).forms, forms, nforms);
    string s;
    for (int i = 0; i < nforms; i++) Append(s, i ? "\n" : "", BuiltinFormHeader(forms[i]));
    return s;
}

inline bool BuiltinCallLine(const BuiltinDef &b, const ParsedBuiltinForm &f, const Call *c, string &out) {
    auto args = c->ArgNodes();
    if (!(b.flags & BF_TYARGS) && args.empty()) return false;
    string s = b.name;
    if (b.flags & BF_TYARGS) {
        auto targ = b.kind == B_QLIMIT ? c->qtype : (c->rettypes.empty() ? nullptr : c->rettypes[0]);
        if (!targ) return false;
        Append(s, "<", TypeText(targ), ">");
    }
    s += "(";
    for (size_t i = 0; i < args.size(); i++) {
        if (i) s += ", ";
        if (i == 0 && (b.kind == B_THREAD_SPAWN || b.kind == B_THREAD_SPAWN_CONTAINED)) {
            auto wid = Is<Ident>(args[0]);
            if (!wid || !wid->fnref) return false;
            s += wid->fnref->qname;
        } else {
            if (!args[i]->exprtype || args[i]->exprtype->kind == TY_VOID) return false;
            s += TypeText(args[i]->exprtype);
        }
    }
    s += ")";
    vector<TypeExpr *> rets = c->rettypes;
    if (rets.empty() && c->exprtype && c->exprtype->kind != TY_VOID) rets.push_back(c->exprtype);
    if (!f.rets.empty() && rets.empty()) return false;
    if (!rets.empty()) {
        s += " -> ";
        for (size_t i = 0; i < rets.size(); i++) Append(s, i ? ", " : "", TypeText(rets[i]));
    }
    out = std::move(s);
    return true;
}

inline string BuiltinCompletionDetail(const BuiltinDef &b) {
    if (b.flags & BF_PROPERTY) return cat("builtin .", b.name, ": i64");
    ParsedBuiltinForm forms[2];
    int nforms = 0;
    ParseBuiltinForms(BuiltinDocByKind(b.kind).forms, forms, nforms);
    return nforms > 0 ? BuiltinFormHeader(forms[0]) : string("builtin");
}

// A function's declaration as its header line, defaults elided.
inline string FnHeader(const SFunction *sf) {
    string s;
    if (sf->isdeprecated) {
        s += "deprecated ";
        if (!sf->deprecatemsg.empty()) {
            EscapeString(s, sf->deprecatemsg, '"');
            s += " ";
        }
    }
    if (sf->isexport) s += "export ";
    if (sf->isextern) s += "extern ";
    if (sf->trusted) s += "trusted ";
    if (sf->checkfree && !sf->isnested) s += "checkfree ";
    if (sf->isinline) s += "inline ";
    if (sf->issimd) s += "simd ";
    if (sf->isrec) s += "recursive ";
    if (sf->iscoro) s += "coro ";
    if (sf->ispure) s += "pure ";
    s += sf->isthread ? "thread_fn " : "fn ";
    Append(s, sf->qname, GenericsText(sf->generics), "(");
    for (size_t i = 0; i < sf->params.size(); i++) {
        auto &p = sf->params[i];
        if (i) s += ", ";
        if (p.isvar) s += "var ";
        s += p.name;
        if (p.type) Append(s, p.isdistinct ? ": distinct " : ": ", TypeText(p.type));
        if (p.defaultval) s += " = ...";
    }
    s += ")";
    if (sf->has_rets && !sf->rets.empty()) {
        s += " -> ";
        for (size_t i = 0; i < sf->rets.size(); i++) {
            if (i) s += ", ";
            s += TypeText(sf->rets[i]);
        }
    }
    if (sf->yieldtype) Append(s, " yield ", TypeText(sf->yieldtype));
    if (sf->resumetype) Append(s, " resume ", TypeText(sf->resumetype));
    return s;
}

// The specializations a function has, as `name(argument types)`, in the
// order they were made. Ones the key tells apart by what the types do not
// show (the roots an argument holds, say) read alike and are listed once.
inline vector<string> SpecLines(const SFunction *sf) {
    vector<string> lines;
    for (auto sp : sf->specs) {
        if (sp->isfunval) continue;
        auto s = cat(sf->qname, "(");
        for (size_t i = 0; i < sp->argtypes.size(); i++) {
            if (i) s += ", ";
            for (auto li : sp->litparams) if (li == (int)i) s += "literal ";
            s += TypeText(sp->argtypes[i]);
        }
        s += ")";
        if (find(lines.begin(), lines.end(), s) == lines.end()) lines.push_back(std::move(s));
    }
    return lines;
}

// SpecLines, up to `most` of them.
inline string SpecsText(const SFunction *sf, size_t most) {
    string s;
    auto lines = SpecLines(sf);
    for (size_t i = 0; i < lines.size(); i++) {
        if (i == most) {
            Append(s, "\n... ", lines.size() - most, " more");
            break;
        }
        Append(s, s.empty() ? "" : "\n", lines[i]);
    }
    return s;
}

// The keyword of a `let`, `var` or `const` declaration.
inline const char *VarKeyword(const VarDecl *vd) {
    return vd->isreduce ? "reduce var " : vd->isconst ? "const " : vd->isvar ? "var " : "let ";
}

// Hover headers show at most this many bytes of a constant string initializer.
inline constexpr size_t MAXCONSTSTR = 64;

// Quote and escape a constant string initializer for hover, truncating at a
// UTF-8 code-point boundary within max source bytes and escaping non-UTF-8
// bytes as \xNN so the JSON-RPC stream stays valid UTF-8.
inline void AppendConstStrHover(string &out, string_view v, size_t max = MAXCONSTSTR) {
    out += '"';
    size_t i = 0;
    auto truncated = false;
    while (i < v.size()) {
        auto seq = Utf8CharAt(v.data() + i, v.data() + v.size());
        size_t step = seq.size() ? seq.size() : 1;
        if (i + step > max) {
            truncated = true;
            break;
        }
        if (seq.size() > 1) {
            out += seq;
        } else {
            char c = v[i];
            switch (c) {
                case '\n': out += "\\n"; break;
                case '\t': out += "\\t"; break;
                case '\r': out += "\\r"; break;
                case 0:    out += "\\0"; break;
                case '\\': out += "\\\\"; break;
                case '"':  out += "\\\""; break;
                default:
                    if (seq.empty() || (uint8_t)c < 0x20 || (uint8_t)c == 0x7F) {
                        char buf[8];
                        snprintf(buf, sizeof(buf), "\\x%02x", (uint8_t)c);
                        out += buf;
                    } else {
                        out += c;
                    }
            }
        }
        i += step;
    }
    if (truncated) out += "...";
    out += '"';
}

// ` = value` for a `let` or `const` whose initializer the checker folded to
// a constant (VarDef::constknown), or whose literal bool/string was recorded
// in Analysis::constextra.
inline string ConstValueText(const Analysis &an, const VarDef *d) {
    auto t = d ? d->type : nullptr;
    if (!t || d->isvar || d->refwrite) return {};
    if (d->constknown) {
        for (auto f = d->constsrc; f; f = f->constfrom)
            if (f->refwrite) return {};
        if (t->kind == TY_FLT) {
            string s = " = ";
            // An integer converts to f32 with one rounding, as the program's does.
            auto u = (uint64_t)d->constval;
            if (IsF32(t)) CatFloat(s, d->constflt ? (float)d->constfval : d->constuns ? (float)u : (float)d->constval);
            else CatFloat(s, d->constflt ? d->constfval : d->constuns ? (double)u : (double)d->constval);
            return s;
        }
        if (IsIntT(t)) {
            auto v = WrapStorage(d->constval, t->intstorage);
            auto dec = t->intstorage == IS_U64 ? cat((uint64_t)v) : cat(v);
            if (auto it = an.constextra.find(d); it != an.constextra.end() && it->second.kind == ConstExtra::INTTEXT) {
                auto text = it->second.text;
                auto nondec = text[0] == '\'' || text.rfind("0x", 0) == 0 || text.rfind("0X", 0) == 0;
                return nondec ? cat(" = ", text, " // ", dec) : cat(" = ", text);
            }
            return cat(" = ", dec);
        }
    }
    if (auto it = an.constextra.find(d); it != an.constextra.end()) {
        if (it->second.kind == ConstExtra::BOOL) return it->second.bval ? " = true" : " = false";
        if (it->second.kind == ConstExtra::STR) {
            string s = " = ";
            AppendConstStrHover(s, it->second.text);
            return s;
        }
    }
    return {};
}

// A constant value for slot `i` of a declaration only when every checked
// clone of that declaration agrees on it (e.g. not across distinct `const for`
// iterations or generic instantiations with different values).
inline string DeclConstValue(const Analysis &an, const VarDecl *src, size_t i) {
    if (!src) return {};
    auto agree = [&](bool exemplar) -> pair<bool, string> {
        auto any = false;
        string val;
        auto check = [&](const Node *n) {
            if (an.FromExemplar(n) != exemplar) return true;
            auto x = Is<VarDecl>(n);
            auto d = (x && x->defs.size() > i) ? x->defs[i] : nullptr;
            if (!d || !d->type) return true;
            auto s = ConstValueText(an, d);
            if (s.empty()) { any = true; val.clear(); return false; }
            if (!any) { any = true; val = std::move(s); }
            else if (val != s) { val.clear(); return false; }
            return true;
        };
        if (!check(src)) return { true, {} };
        if (auto it = an.clones.find(src); it != an.clones.end())
            for (auto c : it->second) if (!check(c)) return { true, {} };
        return { any, val };
    };
    auto [realany, realval] = agree(false);
    if (realany) return realval;
    return agree(true).second;
}

inline string VarDefHeader(const Analysis &an, const VarDef *vd, const VarDecl *decl = nullptr, size_t idx = 0) {
    auto s = decl ? string(VarKeyword(decl))
                  : vd->isparam ? cat("parameter ", vd->isvar ? "var " : "")
                                : string(vd->isreduce ? "reduce var " : vd->isvar ? "var " : "let ");
    Append(s, vd->name, ": ", TypeText(vd->type));
    if (decl) Append(s, DeclConstValue(an, decl, idx));
    return s;
}

// A documentation comment as Markdown: each line less its `//` and one
// space.
inline string DocText(string_view doc) {
    string s;
    for (size_t pos = 0; pos <= doc.size();) {
        auto end = doc.find('\n', pos);
        if (end == string_view::npos) end = doc.size();
        auto line = doc.substr(pos, end - pos);
        if (!line.empty() && line.back() == '\r') line.remove_suffix(1);
        auto first = line.find_first_not_of(" \t");
        if (first != string_view::npos) line.remove_prefix(first);
        if (line.substr(0, 2) == "//") line.remove_prefix(2);
        if (!line.empty() && line[0] == ' ') line.remove_prefix(1);
        if (!s.empty()) s += '\n';
        s += line;
        pos = end + 1;
    }
    return s;
}

// The enum a variant belongs to: the one whose variants hold it.
inline SEnum *EnumOfVariant(const Ast &ast, const SVariant *v) {
    for (auto en : ast.enums)
        if (v >= en->variants.data() && v < en->variants.data() + en->variants.size()) return en;
    return nullptr;
}

inline string VariantHeader(const SEnum *en, const SVariant *v) {
    auto s = cat(en ? string(en->qname) : string("?"), ".", v->name);
    if (v->has_payload) {
        s += " {";
        auto first = true;
        for (auto &f : v->fields) {
            if (f.ispad) continue;
            Append(s, first ? " " : ", ", f.name, ": ", TypeText(f.type));
            first = false;
        }
        s += " }";
    }
    return s;
}

// The field a member access names, by the object's type: a struct's, or a
// variant's payload's.
inline const Field *FieldOfDot(const Dot *d) {
    if (d->fieldidx < 0 || !d->obj) return nullptr;
    auto t = d->obj->exprtype;
    while (t && t->kind == TY_REF) t = t->ref->sub;
    if (!t) return nullptr;
    const vector<Field> *fields = nullptr;
    if (t->kind == TY_STRUCT) fields = &t->struc->st->fields;
    else if (t->kind == TY_VARIANT && t->var->variant) fields = &t->var->variant->fields;
    if (!fields || d->fieldidx >= (int)fields->size()) return nullptr;
    return &(*fields)[(size_t)d->fieldidx];
}

// The checked call whose callee the occurrence is: the innermost call
// starting there, in the first specialization that resolved it.
inline const Call *ResolvedCall(const Located &loc, const Occurrence &occ) {
    if (!occ.call) return nullptr;
    auto c = loc.an->Find(occ.call, [](const Node *n) {
        auto x = Is<Call>(n);
        return x && (x->spec || x->builtin >= 0 || !x->dispatch.empty() || x->fvbody);
    });
    return c ? Is<Call>(c) : nullptr;
}

inline const SFunction *CalleeOf(const Call *c) {
    if (!c || c->builtin >= 0) return nullptr;
    if (c->spec) return c->spec->sf;
    if (!c->dispatch.empty() && c->dispatch[0]) return c->dispatch[0]->sf;
    return nullptr;
}

// The first clone of a name the check resolved to a variable, function or integer generic.
inline const Ident *ResolvedIdent(const Analysis &an, const Occurrence &occ) {
    auto c = an.Find(occ.node, [](const Node *n) {
        auto x = Is<Ident>(n);
        return x && (x->vdef || x->fnref || x->genericint);
    });
    return c ? Is<Ident>(c) : nullptr;
}

// The first clone of a member the check resolved to a field, a builtin
// member or a variant.
inline const Dot *ResolvedDot(const Analysis &an, const Occurrence &occ) {
    auto c = an.Find(occ.node, [](const Node *n) {
        auto x = Is<Dot>(n);
        return x && (x->fieldidx >= 0 || x->member >= 0 || x->variantconst);
    });
    return c ? Is<Dot>(c) : nullptr;
}

// The first clone of a call the check resolved to a specialization.
inline const Call *SpecializedCall(const Analysis &an, const Call *call) {
    auto c = an.Find(call, [](const Node *n) {
        auto x = Is<Call>(n);
        return x && x->builtin < 0 && x->spec;
    });
    return c ? Is<Call>(c) : nullptr;
}

// The first clone of a call the check resolved to a builtin.
inline const Call *ResolvedBuiltinCall(const Analysis &an, const Call *call) {
    auto c = an.Find(call, [](const Node *n) {
        auto x = Is<Call>(n);
        return x && x->builtin >= 0;
    });
    return c ? Is<Call>(c) : nullptr;
}

inline TypeExpr *DerefType(TypeExpr *t) {
    while (t && t->kind == TY_REF && t->ref->sub) t = t->ref->sub;
    return t;
}

// The overloads a UFCS call's name resolves to past the scopes around it,
// which depend on its receiver's type where a check gave it one.
inline const vector<SFunction *> &MethodsOf(const Analysis &an, const Dot *d) {
    auto t = DerefType(an.TypeOf(d->obj));
    return t ? an.ast->LookupMethods(d->name, d->ns, t) : an.ast->LookupFunctions(d->name, d->ns);
}

// The field a struct literal's initializer names, in the literal's type as
// the first clone that resolved it has it.
inline const Field *FieldOfInit(const Analysis &an, const Occurrence &occ) {
    auto c = an.Find(occ.node, [](const Node *n) {
        auto x = Is<StructLit>(n);
        return x && (x->variant || (x->sinst && x->sinst->st));
    });
    if (!c) return nullptr;
    auto sl = Is<StructLit>(c);
    auto &fields = sl->variant ? sl->variant->fields : sl->sinst->st->fields;
    for (auto &f : fields) if (!f.ispad && f.name == occ.name) return &f;
    return nullptr;
}

// The variant a match pattern's name resolved to, where the occurrence is
// one.
inline const SVariant *PatternVariantOf(const Analysis &an, const Occurrence &occ) {
    if (occ.kind != Occurrence::IDENT) return nullptr;
    auto it = an.patternvariants.find(occ.node);
    return it == an.patternvariants.end() ? nullptr : it->second;
}

// The global a name stands for where only a constant can stand
// (Analysis::constants); null anywhere else, for a const for's binding,
// which hides the global of its name, and where no global has the name.
inline const VarDef *ConstantNamed(const Analysis &an, const Node *n) {
    auto id = Is<Ident>(n);
    if (!id || !an.constants.count(n) || n->expansionbinding || an.patternvariants.count(n)) return nullptr;
    auto g = an.ast->LookupGlobal(id->name, id->ns);
    return g && !g->defs.empty() ? g->defs[0] : nullptr;
}

// What a STORAGE occurrence names: a global array, or the root struct with
// the array in it and then that field, as a variable of its own. Null where
// the check did not resolve it.
inline const VarDef *StorageNamed(const Occurrence &occ) {
    auto arr = occ.type->kind == TY_REF ? occ.type->ref->pool : occ.type->ix->arr;
    return !occ.index && arr && arr->componentowner ? arr->componentowner : arr;
}
inline const Field *FieldOfStorage(const Occurrence &occ) {
    auto c = occ.index ? StorageNamed(occ) : nullptr;
    if (!c || !c->componentowner || c->componentfield < 0) return nullptr;
    auto t = c->componentowner->type;
    return t && t->kind == TY_STRUCT ? &t->struc->st->fields[(size_t)c->componentfield] : nullptr;
}

// The leaf of a spelling: what follows its last `::`.
inline string_view LeafOf(string_view spelled) {
    auto q = spelled.rfind("::");
    return q == string_view::npos ? spelled : spelled.substr(q + 2);
}

// The extent in a file of what runs from a start place to an end place, as
// offsets: -1 for a start not in the file, and the start for an end not
// known or not in it.
inline pair<int64_t, int64_t> ExtentIn(const FileIndex &f, Line start, Line end) {
    if (start.fileidx != f.fileidx || start.line <= 0) return { -1, -1 };
    auto s = f.text.OffsetOf(start.line, start.col);
    auto e = end.line > 0 && end.fileidx == f.fileidx ? f.text.OffsetOf(end.line, end.col) : s;
    return { s, max(s, e) };
}

// A node's extent in its file, from its anchor; -1 for none.
inline pair<int64_t, int64_t> NodeExtent(const FileIndex &f, const Node *n) {
    return n ? ExtentIn(f, n->line, n->end) : pair<int64_t, int64_t> { -1, -1 };
}

// A declaration node's extent, at the file's start where not known.
inline pair<size_t, size_t> ExtentOf(const FileIndex &f, const Node *n) {
    auto [start, end] = NodeExtent(f, n);
    return { (size_t)max<int64_t>(start, 0), (size_t)max<int64_t>(end, 0) };
}

// Whether a declaration's extent, its end known, holds an offset; -1 for
// none, else where it starts.
inline int64_t StartAround(const FileIndex &f, Line start, Line end, size_t offset) {
    auto [s, e] = ExtentIn(f, start, end);
    return end.line > 0 && s >= 0 && (size_t)s <= offset && offset <= (size_t)e ? s : -1;
}

// The functions whose declarations hold an offset in a file, innermost
// first.
inline vector<SFunction *> FunctionsAround(const Analysis &an, const FileIndex &f, size_t offset) {
    vector<pair<int64_t, SFunction *>> around;
    for (auto sf : an.sourcefunctions)
        if (auto s = StartAround(f, sf->line, sf->end, offset); s >= 0) around.push_back({ s, sf });
    sort(around.begin(), around.end(), [](auto &x, auto &y) { return x.first > y.first; });
    vector<SFunction *> fns;
    for (auto &a : around) fns.push_back(a.second);
    return fns;
}

// The type parameter a name at a place refers to: the innermost function
// declared around the place that has one so named, or an outer one of
// its, else the struct or enum declared there.
inline const GenericParam *GenericAt(const Analysis &an, int fileidx, size_t offset, string_view name) {
    auto &f = an.files[(size_t)fileidx];
    auto named = [&](const vector<GenericParam> &gs) -> const GenericParam * {
        for (auto &g : gs) if (g.name == name) return &g;
        return nullptr;
    };
    auto around = FunctionsAround(an, f, offset);
    for (const SFunction *sf = around.empty() ? nullptr : around[0]; sf; sf = sf->outer)
        if (auto g = named(sf->generics)) return g;
    for (auto st : an.ast->structs)
        if (StartAround(f, st->line, st->end, offset) >= 0) if (auto g = named(st->generics)) return g;
    for (auto en : an.ast->enums)
        if (StartAround(f, en->line, en->end, offset) >= 0) if (auto g = named(en->generics)) return g;
    return nullptr;
}

// Nested `fn` declarations of `name` visible at `offset` in `f`, from the
// innermost enclosing block/function outward (mirroring LookupLocalFns without
// typechecker frame state).
inline vector<SFunction *> LocalFnsAt(const Analysis &an, const FileIndex &f, size_t offset, string_view name) {
    if (name.find("::") != string_view::npos) return {};
    auto contains = [&](const Node *n) {
        auto [s, e] = NodeExtent(f, n);
        return s >= 0 && (size_t)s <= offset && offset <= (size_t)e;
    };
    auto around = FunctionsAround(an, f, offset);
    for (size_t fi = 0; fi < around.size(); fi++) {
        auto sf = around[fi];
        if (!sf->body) continue;
        vector<SFunction *> best;
        function<void(Node *)> walk = [&](Node *n) {
            if (!n || !contains(n)) return;
            if (auto b = Is<Block>(n)) {
                vector<SFunction *> here;
                for (auto st : b->stmts) {
                    if (auto fd = Is<FnDecl>(st); fd && fd->sf->name == name) {
                        auto s = NodeExtent(f, st).first;
                        if (fi > 0 || (s >= 0 && (size_t)s <= offset)) here.push_back(fd->sf);
                    }
                    walk(st);
                }
                walk(b->tail);
                if (!here.empty() && best.empty()) best = std::move(here);
                return;
            }
            n->Children(walk);
        };
        walk(sf->body);
        if (!best.empty()) return best;
    }
    return {};
}

struct UfcsTarget {
    vector<SFunction *> fns;
    const BuiltinDef *builtin = nullptr;
};

// Unresolved `a.f(...)` lookup matching TypeCheck::CheckUfcsCall's order:
// BF_MEMBER builtins on TY_ARRAY first, then struct field shadowing, then
// type-parameter shadowing, then enclosing local functions, then MethodsOf,
// then remaining compatible builtins (or any callable builtin when receiver type is unknown/opaque).
inline UfcsTarget ResolveUfcs(const Located &loc, size_t offset, const Dot *d) {
    auto &an = *loc.an;
    auto rt = DerefType(an.TypeOf(d->obj));
    auto b = LookupBuiltin(d->name);
    if (b && (b->flags & BF_PROPERTY)) b = nullptr;
    if (rt && rt->kind == TY_ARRAY && b && (b->flags & BF_MEMBER))
        return { {}, b };
    if (rt && rt->kind == TY_STRUCT)
        for (auto &f : rt->struc->st->fields)
            if (!f.ispad && f.name == d->name) return {};
    if (d->name.find("::") == string_view::npos && GenericAt(an, loc.fi->fileidx, offset, d->name))
        return {};
    auto lfns = LocalFnsAt(an, *loc.fi, offset, d->name);
    if (!lfns.empty()) return { std::move(lfns), nullptr };
    auto &fns = rt ? an.ast->LookupMethods(d->name, d->ns, rt)
                   : an.ast->LookupFunctions(d->name, d->ns);
    if (!fns.empty()) return { fns, nullptr };
    if (b && (!rt || IsOpaque(rt) || !(b->flags & BF_MEMBER) || (RecvKindOf(rt) & b->recv)))
        return { {}, b };
    return {};
}

// Non-call property (`.len`, `.cap`) when the receiver type is known to support it.
inline const BuiltinDef *ResolveDotProperty(const Analysis &an, const Dot *d) {
    auto g = ConstantNamed(an, d->obj);
    auto rt = DerefType(g ? g->type : an.TypeOf(d->obj));
    if (!rt) return nullptr;
    auto b = LookupBuiltin(d->name);
    return b && (b->flags & BF_PROPERTY) && (RecvKindOf(rt) & b->recv) ? b : nullptr;
}

// --- positions in results ---------------------------------------------------

inline void WritePosition(JsonOut &j, const TextIndex &t, size_t offset) {
    auto [line, character] = t.PositionOf(offset);
    j.BeginObject();
    j.Member("line", (int64_t)line);
    j.Member("character", (int64_t)character);
    j.EndObject();
}

inline void WriteRange(JsonOut &j, const TextIndex &t, size_t start, size_t end) {
    j.BeginObject();
    j.Key("start");
    WritePosition(j, t, start);
    j.Key("end");
    WritePosition(j, t, min(end, t.text.size()));
    j.EndObject();
}

inline void WriteLocation(JsonOut &j, const FileIndex &f, size_t start, size_t end) {
    j.BeginObject();
    j.Member("uri", f.uri);
    j.Key("range");
    WriteRange(j, f.text, start, end);
    j.EndObject();
}

// A declaration's name, as a place: the view the parser kept, else the
// declaration's own place.
inline Place PlaceOfLine(const Analysis &an, Line l, size_t len) {
    Place p;
    if (l.line <= 0 || l.fileidx < 0 || l.fileidx >= (int)an.files.size()) return p;
    auto off = an.files[(size_t)l.fileidx].text.OffsetOf(l.line, l.col);
    if (off < 0) return p;
    p.fileidx = l.fileidx;
    p.start = (size_t)off;
    p.len = len ? len : max<size_t>(an.files[(size_t)l.fileidx].text.NameLengthAt(p.start), 1);
    return p;
}

inline Place PlaceOfName(const Analysis &an, int fileidx, string_view name, Line fallback) {
    if (fileidx >= 0 && fileidx < (int)an.files.size()) {
        auto off = an.OffsetOfView(fileidx, name);
        if (off >= 0) return Place { fileidx, (size_t)off, name.size() };
    }
    return PlaceOfLine(an, fallback, 0);
}

inline Place PlaceOfFn(const Analysis &an, const SFunction *sf) {
    return PlaceOfName(an, sf->line.fileidx, sf->name, sf->line);
}
// A variable's declaration: its parameter, or the name in its `let`,
// `var`, loop, arm or block (Analysis::defplaces); unknown for a binding
// the source does not spell.
inline Place PlaceOfVarDef(const Analysis &an, const VarDef *vd) {
    if (auto it = an.defplaces.find(vd); it != an.defplaces.end()) return it->second;
    if (vd->isparam) return PlaceOfLine(an, vd->line, vd->name.size());
    return {};
}

inline void WritePlace(JsonOut &j, const Analysis &an, const Place &p) {
    auto &f = an.files[(size_t)p.fileidx];
    WriteLocation(j, f, p.start, p.start + p.len);
}

// --- hover ---------------------------------------------------------------------

struct HoverText {
    string header;      // Goose, in a code block.
    string doc;         // Markdown after it.
    string extra;       // More Goose, in a second code block.
};

// Says where the types a hover shows come from an exemplar check's clone
// (Analysis::exemplarclones) rather than from a call's.
inline void NoteExemplar(HoverText &h, const Analysis &an, const Node *clone) {
    if (!clone || !an.FromExemplar(clone)) return;
    Append(h.doc, h.doc.empty() ? "" : "\n\n",
           "In an exemplar instantiation: nothing instantiates this function, so each type "
           "parameter stands for an opaque type of its own.");
}

// What hover says of a node no check annotated.
inline string NotChecked(const Analysis &an, const Node *n) {
    return an.InExemplar(n) ? "Not checked: the exemplar instantiation ends before this code."
                            : "Not checked: no instantiation reaches this code.";
}

// A function: its header, its documentation and its specializations.
inline HoverText FnHover(const SFunction *sf) {
    return { FnHeader(sf), DocText(sf->doc), SpecsText(sf, 4) };
}

// The functions a name could call where no check resolved it: every
// header, and the first one's documentation.
inline HoverText OverloadsHover(const vector<SFunction *> &fns) {
    HoverText h;
    for (auto sf : fns) Append(h.header, h.header.empty() ? "" : "\n", FnHeader(sf));
    h.doc = DocText(fns[0]->doc);
    return h;
}

// A builtin: its header(s) and documentation.
inline HoverText BuiltinHover(const BuiltinDef &b) {
    return { BuiltinHeader(b), BuiltinDocByKind(b.kind).doc, {} };
}

// A checked call to a builtin: the matched form's header, concrete
// specializations across clones, and documentation.
inline HoverText BuiltinCallHover(const Located &loc, const Occurrence &occ, const BuiltinDef &b) {
    auto &an = *loc.an;
    auto &doc = BuiltinDocByKind(b.kind);
    ParsedBuiltinForm forms[2];
    int nforms = 0;
    ParseBuiltinForms(doc.forms, forms, nforms);
    HoverText h;
    h.doc = doc.doc;
    auto srccall = occ.call;
    const ParsedBuiltinForm *matched = srccall ? MatchBuiltinForm(forms, nforms, srccall->ArgNodes().size()) : nullptr;
    h.header = matched ? BuiltinFormHeader(*matched) : BuiltinHeader(b);
    if (!srccall || !matched) return h;
    vector<string> lines;
    const Node *firstclone = nullptr;
    auto add = [&](const Node *n) {
        auto c = Is<Call>(n);
        if (!c || c->builtin != b.kind) return;
        string line;
        if (!BuiltinCallLine(b, *matched, c, line)) return;
        if (!firstclone) firstclone = c;
        if (find(lines.begin(), lines.end(), line) == lines.end()) lines.push_back(std::move(line));
    };
    add(srccall);
    if (auto it = an.clones.find(srccall); it != an.clones.end())
        for (auto cl : it->second) add(cl);
    for (size_t i = 0; i < lines.size(); i++) {
        if (i == 4) {
            Append(h.extra, "\n... ", lines.size() - 4, " more");
            break;
        }
        Append(h.extra, h.extra.empty() ? "" : "\n", lines[i]);
    }
    if (firstclone) NoteExemplar(h, an, firstclone);
    return h;
}

// A variable, from its declaration and what the check gave it.
inline HoverText VarDefHover(const Analysis &an, const VarDef *vdef) {
    HoverText h;
    auto vd = an.VarDeclOf(vdef);
    size_t idx = 0;
    if (vd) {
        auto leaf = GlobalLeaf(vdef->name);
        for (size_t k = 0; k < vd->names.size(); k++)
            if (vd->names[k] == leaf) { idx = k; break; }
    }
    h.header = VarDefHeader(an, vdef, vd, idx);
    if (vd) h.doc = DocText(vd->doc);
    return h;
}

inline HoverText FieldHover(const Field &f) {
    return { cat(f.isconst ? "let " : "", f.name, ": ", TypeText(f.type)), DocText(f.doc), {} };
}

inline HoverText HoverIdent(const Located &loc, const Occurrence &occ) {
    HoverText h;
    auto &an = *loc.an;
    auto &ast = *an.ast;
    auto id = Is<Ident>(occ.node);
    if (auto v = PatternVariantOf(an, occ)) {
        h.header = VariantHeader(EnumOfVariant(ast, v), v);
        h.doc = DocText(v->doc);
        return h;
    }
    if (auto ci = ResolvedIdent(an, occ)) {
        if (ci->genericint) {
            // The value can differ across specializations, but its declared type cannot.
            h.header = cat("integer generic parameter i64 ", id->name);
        } else if (ci->vdef) {
            h = VarDefHover(an, ci->vdef);
            auto types = an.TypesOf(occ.node, 4);
            if (types.size() > 1) {
                h.extra = "// in other instantiations:";
                for (auto t : types) Append(h.extra, "\n", ci->vdef->name, ": ", TypeText(t));
            }
            NoteExemplar(h, an, ci);
        } else {
            h.header = FnHeader(ci->fnref);
            h.doc = DocText(ci->fnref->doc);
        }
        return h;
    }
    if (auto g = ConstantNamed(an, id); g && g->type) return VarDefHover(an, g);
    if (occ.callee) {
        auto call = ResolvedCall(loc, occ);
        if (auto sf = CalleeOf(call)) return FnHover(sf);
        if (call && call->builtin >= 0) return BuiltinCallHover(loc, occ, BuiltinByKind(call->builtin));
        if (call && call->fvbody) {
            h.header = cat("function value ", id->name);
            return h;
        }
    }
    if (auto en = ast.LookupEnum(id->name, id->ns)) {
        h.header = DeclDetail(en);
        h.doc = DocText(en->doc);
        return h;
    }
    if (auto st = ast.LookupStruct(id->name, id->ns)) {
        h.header = DeclDetail(st);
        h.doc = DocText(st->doc);
        return h;
    }
    auto lfns = LocalFnsAt(an, *loc.fi, occ.start, id->name);
    if (!lfns.empty()) return OverloadsHover(lfns);
    auto &fns = ast.LookupFunctions(id->name, id->ns);
    if (!fns.empty()) return OverloadsHover(fns);
    if (auto b = LookupBuiltin(GlobalLeaf(id->name)); b && !(b->flags & BF_PROPERTY))
        return BuiltinHover(*b);
    h.header = string(id->name);
    h.doc = NotChecked(an, occ.node);
    return h;
}

inline HoverText HoverDot(const Located &loc, const Occurrence &occ) {
    HoverText h;
    auto &an = *loc.an;
    auto &ast = *an.ast;
    auto d = Is<Dot>(occ.node);
    if (auto cd = ResolvedDot(an, occ)) {
        if (cd->variantconst) {
            h.header = VariantHeader(EnumOfVariant(ast, cd->variantconst), cd->variantconst);
            h.doc = DocText(cd->variantconst->doc);
            NoteExemplar(h, an, cd);
            return h;
        } else if (cd->member >= 0 && (builtindefs[cd->member].flags & BF_PROPERTY)) {
            auto &b = builtindefs[cd->member];
            h.header = cat("builtin .", b.name, ": ",
                           cd->exprtype && cd->exprtype->kind != TY_VOID ? TypeText(cd->exprtype) : string("i64"));
            h.doc = BuiltinDocByKind(b.kind).doc;
            NoteExemplar(h, an, cd);
            return h;
        } else if (cd->fieldidx >= 0) {
            auto f = FieldOfDot(cd);
            h.header = cat(f && f->isconst ? "let " : "", cd->name, ": ", TypeText(cd->exprtype));
            if (f) h.doc = DocText(f->doc);
            NoteExemplar(h, an, cd);
            return h;
        }
    }
    if (occ.callee) {
        auto call = ResolvedCall(loc, occ);
        if (auto sf = CalleeOf(call)) return FnHover(sf);
        if (call && call->builtin >= 0) return BuiltinCallHover(loc, occ, BuiltinByKind(call->builtin));
        auto u = ResolveUfcs(loc, occ.start, d);
        if (u.builtin) return BuiltinHover(*u.builtin);
        if (!u.fns.empty()) return OverloadsHover(u.fns);
    } else if (auto b = ResolveDotProperty(an, d)) {
        return BuiltinHover(*b);
    }
    h.header = cat(".", d->name);
    h.doc = NotChecked(an, occ.node);
    return h;
}

// A type name: its declaration, and the type as written where that
// says more (a generic's arguments).
inline HoverText HoverType(const Located &loc, const Occurrence &occ) {
    HoverText h;
    auto t = occ.type;
    if (t->aliasuse) {
        h.header = DeclDetail(t->aliasuse);
        h.doc = DocText(t->aliasuse->doc);
        return h;
    }
    auto written = TypeText(t);
    switch (t->kind) {
        case TY_STRUCT:
            // What resolution gives a name that names nothing.
            if (t->struc->st->unknown) {
                h.header = cat("unknown type ", written);
                break;
            }
            h.header = DeclDetail(t->struc->st);
            h.doc = DocText(t->struc->st->doc);
            if (!t->struc->st->generics.empty()) h.extra = written;
            break;
        case TY_ENUM:
            h.header = DeclDetail(t->enu->en);
            h.doc = DocText(t->enu->en->doc);
            if (!t->enu->en->generics.empty()) h.extra = written;
            break;
        case TY_VARIANT:
            if (t->var->variant) {
                h.header = VariantHeader(EnumOfVariant(*loc.an->ast, t->var->variant), t->var->variant);
                h.doc = DocText(t->var->variant->doc);
            } else {
                h.header = written;
            }
            break;
        case TY_GENERIC:
            h.header = cat("type parameter ", written);
            break;
        default:
            h.header = written;
            break;
    }
    return h;
}

inline HoverText HoverOf(const Located &loc, const Occurrence &occ) {
    HoverText h;
    auto &an = *loc.an;
    switch (occ.kind) {
        case Occurrence::FN:
            h = FnHover(occ.sf);
            break;
        case Occurrence::STRUCT:
            h.header = DeclDetail(occ.st);
            h.doc = DocText(occ.st->doc);
            break;
        case Occurrence::ENUM:
            h.header = DeclDetail(occ.en);
            h.doc = DocText(occ.en->doc);
            break;
        case Occurrence::ALIAS:
            h.header = DeclDetail(occ.al);
            h.doc = DocText(occ.al->doc);
            break;
        case Occurrence::GLOBAL: case Occurrence::LOCAL: {
            auto vd = Is<VarDecl>(occ.node);
            auto i = (size_t)occ.index;
            // A global is checked as written; a local in the body's clones.
            auto c = an.Find(occ.node, [i](const Node *n) {
                auto x = Is<VarDecl>(n);
                return x && x->defs.size() > i && x->defs[i] && x->defs[i]->type;
            });
            auto def = c ? Is<VarDecl>(c)->defs[i] : nullptr;
            h.header = def ? VarDefHeader(an, def, vd, i)
                           : cat(VarKeyword(vd), vd->names[i], ": ",
                                 vd->type ? TypeText(vd->type) : string("?"));
            h.doc = DocText(vd->doc);
            if (c) NoteExemplar(h, an, c);
            else if (!vd->isglobal) Append(h.doc, h.doc.empty() ? "" : "\n\n", NotChecked(an, occ.node));
            break;
        }
        case Occurrence::FIELD:
            h = FieldHover(*occ.field);
            break;
        case Occurrence::VARIANT:
            h.header = VariantHeader(occ.en, occ.variant);
            h.doc = DocText(occ.variant->doc);
            break;
        case Occurrence::PARAM: {
            auto &p = *occ.param;
            h.header = cat("parameter ", p.isvar ? "var " : "", p.name);
            if (p.type) {
                Append(h.header, p.isdistinct ? ": distinct " : ": ", TypeText(p.type));
            } else {
                // Untyped: what the specializations gave it.
                auto idx = (size_t)(occ.param - occ.sf->params.data());
                set<string> seen;
                for (auto sp : occ.sf->specs) {
                    if (sp->isfunval || idx >= sp->argtypes.size()) continue;
                    auto s = TypeText(sp->argtypes[idx]);
                    if (seen.insert(s).second && seen.size() <= 4) Append(h.extra, h.extra.empty() ? "" : "\n", p.name, ": ", s);
                }
                for (auto sp : an.ast->exemplarspecs) {
                    if (!seen.empty() || sp->sf != occ.sf || sp->exemplar != occ.sf || idx >= sp->argtypes.size()) continue;
                    h.extra = cat(p.name, ": ", TypeText(sp->argtypes[idx]));
                    if (sp->body) NoteExemplar(h, an, sp->body);
                    seen.insert(h.extra);
                }
                if (seen.empty()) h.doc = "Not checked: no instantiation reaches this code.";
            }
            break;
        }
        case Occurrence::GENERIC:
            h.header = cat(occ.generic->integer ? "integer generic parameter i64 " : "type parameter ", occ.generic->name);
            if (occ.generic->bound) Append(h.header, ": ", TypeText(occ.generic->bound));
            break;
        case Occurrence::BINDER: {
            h.header = string(occ.name);
            TypeExpr *type = nullptr;
            const Node *found = nullptr;
            if (Is<ForLoop>(occ.node)) {
                auto c = an.Find(occ.node, [&](const Node *n) {
                    auto x = Is<ForLoop>(n);
                    return x && (occ.index ? x->idxdef : x->vdef);
                });
                if (c) type = occ.index ? Is<ForLoop>(c)->idxdef->type : Is<ForLoop>(c)->vdef->type;
                found = c;
            } else if (Is<MatchExpr>(occ.node)) {
                auto c = an.Find(occ.node, [&](const Node *n) {
                    auto x = Is<MatchExpr>(n);
                    return x && (size_t)occ.index < x->arms.size() && x->arms[(size_t)occ.index].binder;
                });
                if (c) type = Is<MatchExpr>(c)->arms[(size_t)occ.index].binder->type;
                found = c;
            } else if (auto fv = Is<FunVal>(occ.node)) {
                if (auto it = an.fvbinders.find(fv); it != an.fvbinders.end()) {
                    vector<string> types;
                    for (auto &fb : it->second) {
                        if (fb.idx != occ.index || !fb.vd->type) continue;
                        if (!type) { type = fb.vd->type; found = fb.call; }
                        auto s = TypeText(fb.vd->type);
                        if (types.size() < 4 && find(types.begin(), types.end(), s) == types.end())
                            types.push_back(std::move(s));
                    }
                    if (types.size() > 1) {
                        h.extra = "// in other instantiations:";
                        for (auto &s : types) Append(h.extra, "\n", occ.name, ": ", s);
                    }
                }
            } else if (Is<ConstFor>(occ.node) || Is<ConstIf>(occ.node)) {
                // An arm the const for generates for each entry, or a const
                // if chooses: the types the clones' arms bind here.
                set<string> types;
                for (auto &[vd, p] : an.defplaces)
                    if (p.fileidx == loc.fi->fileidx && p.start == occ.start && vd->type)
                        types.insert(TypeText(vd->type));
                for (auto &t : types)
                    Append(h.extra, h.extra.empty() ? "// in the arms generated:" : "", "\n", occ.name, ": ", t);
            }
            if (type) Append(h.header, ": ", TypeText(type));
            NoteExemplar(h, an, found);
            break;
        }
        case Occurrence::INIT:
            if (auto f = FieldOfInit(an, occ)) h = FieldHover(*f);
            break;
        case Occurrence::STORAGE:
            if (auto f = FieldOfStorage(occ)) h = FieldHover(*f);
            else if (auto g = StorageNamed(occ); !occ.index && g && g->type) h = VarDefHover(an, g);
            break;
        case Occurrence::IDENT: return HoverIdent(loc, occ);
        case Occurrence::DOT:   return HoverDot(loc, occ);
        case Occurrence::TYPE:  return HoverType(loc, occ);
    }
    return h;
}

// In lsp_hover_builtin.h: hover where no occurrence is (an import, a
// builtin scalar type, a type's suffix), and the builtin scalar types'
// documentation, which completion gives their keywords too.
struct ScalarTypeDoc;
inline const ScalarTypeDoc *ScalarTypeDocOf(string_view name);
inline string ScalarTypeDocText(const ScalarTypeDoc &d);
inline bool HoverWithoutOccurrence(const Located &loc, HoverText &h, size_t &start, size_t &end);

inline bool Hover(Workspace &ws, const Json &params, JsonOut &j) {
    Located loc;
    if (!Locate(ws, params, loc)) return false;
    auto occ = loc.fi->At(loc.offset);
    HoverText h;
    size_t rstart = 0, rend = 0;
    if (occ) {
        h = HoverOf(loc, *occ);
        rstart = occ->start;
        rend = occ->start + occ->len;
    } else if (!HoverWithoutOccurrence(loc, h, rstart, rend)) {
        return false;
    }
    if (h.header.empty()) return false;
    auto value = cat("```goose\n", h.header, "\n```");
    if (!h.extra.empty()) Append(value, "\n```goose\n", h.extra, "\n```");
    if (!h.doc.empty()) Append(value, "\n\n", h.doc);
    j.BeginObject();
    j.Key("contents");
    j.BeginObject();
    j.Member("kind", "markdown");
    j.Member("value", value);
    j.EndObject();
    j.Key("range");
    WriteRange(j, loc.fi->text, rstart, rend);
    j.EndObject();
    return true;
}

// --- go to definition ------------------------------------------------------------

inline Place DefinitionOf(const Located &loc, const Occurrence &occ) {
    auto &an = *loc.an;
    auto &ast = *an.ast;
    switch (occ.kind) {
        case Occurrence::FN:      return PlaceOfFn(an, occ.sf);
        case Occurrence::STRUCT:  return PlaceOfName(an, occ.st->line.fileidx, occ.st->name, occ.st->line);
        case Occurrence::ENUM:    return PlaceOfName(an, occ.en->line.fileidx, occ.en->name, occ.en->line);
        case Occurrence::ALIAS:   return PlaceOfName(an, occ.al->line.fileidx, occ.al->name, occ.al->line);
        case Occurrence::FIELD:   return PlaceOfLine(an, occ.field->line, occ.field->name.size());
        case Occurrence::VARIANT: return PlaceOfLine(an, occ.variant->line, occ.variant->name.size());
        case Occurrence::PARAM:   return PlaceOfLine(an, occ.param->line, occ.param->name.size());
        case Occurrence::GENERIC: return PlaceOfLine(an, occ.generic->line, occ.generic->name.size());
        case Occurrence::GLOBAL: case Occurrence::LOCAL: case Occurrence::BINDER:
            return Place { loc.fi->fileidx, occ.start, occ.len };
        case Occurrence::INIT:
            if (auto f = FieldOfInit(an, occ)) return PlaceOfLine(an, f->line, f->name.size());
            return {};
        case Occurrence::STORAGE:
            if (auto f = FieldOfStorage(occ)) return PlaceOfLine(an, f->line, f->name.size());
            if (auto g = StorageNamed(occ); !occ.index && g) return PlaceOfVarDef(an, g);
            return {};
        case Occurrence::IDENT: {
            auto id = Is<Ident>(occ.node);
            if (auto v = PatternVariantOf(an, occ)) return PlaceOfLine(an, v->line, v->name.size());
            if (auto ci = ResolvedIdent(an, occ)) {
                if (ci->genericint) {
                    if (auto g = GenericAt(an, loc.fi->fileidx, occ.start, id->name); g && g->integer)
                        return PlaceOfLine(an, g->line, g->name.size());
                    return {};
                }
                return ci->vdef ? PlaceOfVarDef(an, ci->vdef) : PlaceOfFn(an, ci->fnref);
            }
            if (auto g = ConstantNamed(an, id)) return PlaceOfVarDef(an, g);
            if (occ.callee)
                if (auto call = ResolvedCall(loc, occ)) {
                    auto sf = CalleeOf(call);
                    return sf ? PlaceOfFn(an, sf) : Place {};
                }
            if (auto en = ast.LookupEnum(id->name, id->ns))
                return PlaceOfName(an, en->line.fileidx, en->name, en->line);
            if (auto st = ast.LookupStruct(id->name, id->ns))
                return PlaceOfName(an, st->line.fileidx, st->name, st->line);
            auto lfns = LocalFnsAt(an, *loc.fi, occ.start, id->name);
            if (!lfns.empty()) return PlaceOfFn(an, lfns[0]);
            auto &fns = ast.LookupFunctions(id->name, id->ns);
            if (!fns.empty()) return PlaceOfFn(an, fns[0]);
            return {};
        }
        case Occurrence::DOT: {
            auto d = Is<Dot>(occ.node);
            auto c = an.Find(occ.node, [](const Node *n) {
                auto x = Is<Dot>(n);
                return x && (x->fieldidx >= 0 || x->variantconst);
            });
            if (c) {
                auto cd = Is<Dot>(c);
                if (cd->variantconst) return PlaceOfLine(an, cd->variantconst->line, cd->variantconst->name.size());
                if (auto f = FieldOfDot(cd)) return PlaceOfLine(an, f->line, f->name.size());
            }
            if (occ.callee) {
                if (auto call = ResolvedCall(loc, occ)) {
                    auto sf = CalleeOf(call);
                    return sf ? PlaceOfFn(an, sf) : Place {};
                }
                auto u = ResolveUfcs(loc, occ.start, d);
                if (!u.fns.empty()) return PlaceOfFn(an, u.fns[0]);
            }
            return {};
        }
        case Occurrence::TYPE: {
            auto t = occ.type;
            if (t->aliasuse)
                return PlaceOfName(an, t->aliasuse->line.fileidx, t->aliasuse->name, t->aliasuse->line);
            switch (t->kind) {
                case TY_STRUCT:
                    if (t->struc->st->unknown) return {};
                    return PlaceOfName(an, t->struc->st->line.fileidx, t->struc->st->name, t->struc->st->line);
                case TY_ENUM:    return PlaceOfName(an, t->enu->en->line.fileidx, t->enu->en->name, t->enu->en->line);
                case TY_VARIANT: return t->var->variant ? PlaceOfLine(an, t->var->variant->line, t->var->variant->name.size()) : Place {};
                case TY_GENERIC:
                    if (auto g = GenericAt(an, loc.fi->fileidx, occ.start, t->named->name))
                        return PlaceOfLine(an, g->line, g->name.size());
                    return {};
                default:         return {};
            }
        }
    }
    return {};
}

inline bool Definition(Workspace &ws, const Json &params, JsonOut &j) {
    Located loc;
    if (!Locate(ws, params, loc)) return false;
    auto &an = *loc.an;
    if (auto occ = loc.fi->At(loc.offset)) {
        auto p = DefinitionOf(loc, *occ);
        if (!p.Known()) return false;
        WritePlace(j, an, p);
        return true;
    }
    // On an import: the file it imports.
    for (auto &imp : an.ast->imports) {
        auto [start, end] = ExtentIn(*loc.fi, imp.line, imp.end);
        if (start < 0 || (int64_t)loc.offset < start || (int64_t)loc.offset > end) continue;
        auto f = an.FileOf(PathKey(imp.path));
        j.BeginObject();
        j.Member("uri", f >= 0 ? an.files[(size_t)f].uri : UriOfPath(CanonicalPath(imp.path)));
        j.Key("range");
        j.Raw("{\"start\":{\"line\":0,\"character\":0},\"end\":{\"line\":0,\"character\":0}}");
        j.EndObject();
        return true;
    }
    return false;
}

// --- symbols ------------------------------------------------------------------------

// LSP SymbolKind.
enum SymbolKind {
    SK_NAMESPACE = 3, SK_CLASS = 5, SK_FIELD = 8, SK_ENUM = 10, SK_FUNCTION = 12, SK_VARIABLE = 13,
    SK_CONSTANT = 14, SK_STRUCT = 23, SK_ENUMMEMBER = 22, SK_TYPEPARAMETER = 26
};

inline void WriteDocumentSymbol(JsonOut &j, const FileIndex &f, string_view name, int kind,
                                pair<size_t, size_t> extent, Place sel,
                                const function<void()> &children = {}) {
    j.BeginObject();
    j.Member("name", name);
    j.Member("kind", (int64_t)kind);
    j.Key("range");
    WriteRange(j, f.text, extent.first, extent.second);
    j.Key("selectionRange");
    if (sel.Known() && sel.fileidx == f.fileidx) WriteRange(j, f.text, sel.start, sel.start + sel.len);
    else WriteRange(j, f.text, extent.first, extent.first);
    if (children) {
        j.Key("children");
        j.BeginArray();
        children();
        j.EndArray();
    }
    j.EndObject();
}

// A function's symbol, with the functions declared in its body as children.
inline void WriteFnSymbol(JsonOut &j, const Analysis &an, const FileIndex &f, const FnDecl *fd) {
    auto sf = fd->sf;
    WriteDocumentSymbol(j, f, sf->name, SK_FUNCTION, ExtentOf(f, fd), PlaceOfFn(an, sf), [&] {
        function<void(const Node *)> nested = [&](const Node *n) {
            if (!n) return;
            if (auto inner = Is<FnDecl>(n)) {
                WriteFnSymbol(j, an, f, inner);
                return;
            }
            n->Children([&](Node *ch) { nested(ch); });
        };
        if (sf->body) nested(sf->body);
    });
}

inline bool DocumentSymbols(Workspace &ws, const Json &params, JsonOut &j) {
    Located loc;
    if (!Locate(ws, params, loc, false)) return false;
    auto &an = *loc.an;
    auto &f = *loc.fi;
    j.BeginArray();
    for (auto d : an.ast->topdecls) {
        if (d->line.fileidx != f.fileidx) continue;
        if (auto fd = Is<FnDecl>(d)) {
            WriteFnSymbol(j, an, f, fd);
        } else if (auto sd = Is<StructDecl>(d)) {
            auto st = sd->st;
            WriteDocumentSymbol(j, f, st->name, SK_STRUCT, ExtentOf(f, d),
                                PlaceOfName(an, st->line.fileidx, st->name, st->line), [&] {
                for (auto &fld : st->fields) {
                    if (fld.ispad) continue;
                    auto p = PlaceOfLine(an, fld.line, fld.name.size());
                    WriteDocumentSymbol(j, f, fld.name, SK_FIELD, { p.start, p.start + p.len }, p);
                }
            });
        } else if (auto ed = Is<EnumDecl>(d)) {
            auto en = ed->en;
            WriteDocumentSymbol(j, f, en->name, SK_ENUM, ExtentOf(f, d),
                                PlaceOfName(an, en->line.fileidx, en->name, en->line), [&] {
                for (auto &v : en->variants) {
                    auto p = PlaceOfLine(an, v.line, v.name.size());
                    WriteDocumentSymbol(j, f, v.name, SK_ENUMMEMBER, { p.start, p.start + p.len }, p);
                }
            });
        } else if (auto ad = Is<AliasDecl>(d)) {
            auto al = ad->al;
            WriteDocumentSymbol(j, f, al->name, SK_TYPEPARAMETER, ExtentOf(f, d),
                                PlaceOfName(an, al->line.fileidx, al->name, al->line));
        } else if (auto vd = Is<VarDecl>(d)) {
            for (auto &name : vd->names)
                WriteDocumentSymbol(j, f, name, vd->isvar ? SK_VARIABLE : SK_CONSTANT, ExtentOf(f, d),
                                    PlaceOfName(an, d->line.fileidx, name, d->line));
        }
    }
    j.EndArray();
    return true;
}

inline bool WorkspaceSymbols(Workspace &ws, const Json &params, JsonOut &j) {
    auto query = JsonStr(params.Get("query"));
    for (auto &c : query) c = (char)tolower((uint8_t)c);
    auto matches = [&](string_view name) {
        if (query.empty()) return true;
        string lower(name);
        for (auto &c : lower) c = (char)tolower((uint8_t)c);
        return lower.find(query) != string::npos;
    };
    set<pair<string, size_t>> seen;
    size_t count = 0;
    j.BeginArray();
    auto write = [&](const Analysis &an, string_view name, string_view ns, int kind, Place p) {
        if (!p.Known() || !matches(name) || count >= 1000) return;
        auto &f = an.files[(size_t)p.fileidx];
        if (!seen.insert({ f.uri, p.start }).second) return;
        count++;
        j.BeginObject();
        j.Member("name", name);
        j.Member("kind", (int64_t)kind);
        if (!ns.empty()) j.Member("containerName", ns);
        j.Key("location");
        WriteLocation(j, f, p.start, p.start + p.len);
        j.EndObject();
    };
    for (auto &r : ws.roots) {
        if (!r->analysis) continue;
        auto &an = *r->analysis;
        auto &ast = *an.ast;
        for (auto sf : ast.functions)
            if (!sf->isnested) write(an, sf->name, sf->ns, SK_FUNCTION, PlaceOfFn(an, sf));
        for (auto st : ast.structs)
            write(an, st->name, st->ns, SK_STRUCT, PlaceOfName(an, st->line.fileidx, st->name, st->line));
        for (auto en : ast.enums)
            write(an, en->name, en->ns, SK_ENUM, PlaceOfName(an, en->line.fileidx, en->name, en->line));
        for (auto al : ast.aliases)
            write(an, al->name, al->ns, SK_TYPEPARAMETER, PlaceOfName(an, al->line.fileidx, al->name, al->line));
        for (auto g : ast.globals)
            for (auto &name : g->names)
                write(an, name, g->ns, g->isvar ? SK_VARIABLE : SK_CONSTANT,
                      PlaceOfName(an, g->line.fileidx, name, g->line));
    }
    j.EndArray();
    return true;
}

// --- semantic tokens ------------------------------------------------------------------

// The legend the server declares: token types by index, modifiers by bit.
inline const char *const SEMANTIC_TYPES[] = {
    "namespace", "type", "struct", "enum", "enumMember", "typeParameter", "parameter", "variable",
    "property", "function", "method", "keyword", "comment", "string", "number", "macro", "operator"
};
enum SemanticType {
    ST_NAMESPACE, ST_TYPE, ST_STRUCT, ST_ENUM, ST_ENUMMEMBER, ST_TYPEPARAMETER, ST_PARAMETER,
    ST_VARIABLE, ST_PROPERTY, ST_FUNCTION, ST_METHOD, ST_KEYWORD, ST_COMMENT, ST_STRING,
    ST_NUMBER, ST_MACRO, ST_OPERATOR
};
inline const char *const SEMANTIC_MODIFIERS[] = { "declaration", "readonly", "defaultLibrary" };
enum SemanticModifier { SM_DECLARATION = 1, SM_READONLY = 2, SM_DEFAULTLIBRARY = 4 };

// The token an occurrence is, or -1 for none.
inline int SemanticTokenOf(const Located &loc, const Occurrence &occ, int &modifiers) {
    auto &an = *loc.an;
    auto &ast = *an.ast;
    modifiers = 0;
    auto readonly = [&](bool isvar) { return isvar ? 0 : SM_READONLY; };
    switch (occ.kind) {
        case Occurrence::FN:      modifiers = SM_DECLARATION; return ST_FUNCTION;
        case Occurrence::STRUCT:  modifiers = SM_DECLARATION; return ST_STRUCT;
        case Occurrence::ENUM:    modifiers = SM_DECLARATION; return ST_ENUM;
        case Occurrence::ALIAS:   modifiers = SM_DECLARATION; return ST_TYPE;
        case Occurrence::VARIANT: modifiers = SM_DECLARATION; return ST_ENUMMEMBER;
        case Occurrence::GENERIC:
            modifiers = SM_DECLARATION | (occ.generic->integer ? SM_READONLY : 0);
            return occ.generic->integer ? ST_PARAMETER : ST_TYPEPARAMETER;
        case Occurrence::FIELD:   modifiers = SM_DECLARATION | readonly(occ.isvar); return ST_PROPERTY;
        case Occurrence::PARAM:   modifiers = SM_DECLARATION | readonly(occ.isvar); return ST_PARAMETER;
        case Occurrence::GLOBAL: case Occurrence::LOCAL: case Occurrence::BINDER:
            modifiers = SM_DECLARATION | readonly(occ.isvar);
            return ST_VARIABLE;
        case Occurrence::TYPE:
            if (occ.type->aliasuse) return ST_TYPE;
            switch (occ.type->kind) {
                case TY_STRUCT:  return occ.type->struc->st->unknown ? -1 : ST_STRUCT;
                case TY_ENUM:    return ST_ENUM;
                case TY_VARIANT: return ST_ENUMMEMBER;
                case TY_GENERIC: return ST_TYPEPARAMETER;
                default:         return -1;
            }
        case Occurrence::INIT: return ST_PROPERTY;
        case Occurrence::STORAGE:
            if (occ.index) return ST_PROPERTY;
            if (auto g = StorageNamed(occ)) modifiers = readonly(g->isvar);
            return ST_VARIABLE;
        case Occurrence::IDENT: {
            auto id = Is<Ident>(occ.node);
            if (PatternVariantOf(an, occ)) return ST_ENUMMEMBER;
            if (auto ci = ResolvedIdent(an, occ)) {
                if (ci->genericint) { modifiers = SM_READONLY; return ST_PARAMETER; }
                if (ci->fnref) return ST_FUNCTION;
                modifiers = readonly(ci->vdef->isvar);
                return ci->vdef->isparam ? ST_PARAMETER : ST_VARIABLE;
            }
            if (auto g = ConstantNamed(an, id)) {
                modifiers = readonly(g->isvar);
                return ST_VARIABLE;
            }
            if (occ.callee) {
                auto call = ResolvedCall(loc, occ);
                if (call && call->fvbody) return ST_VARIABLE;
                auto b = LookupBuiltin(GlobalLeaf(id->name));
                if ((call && call->builtin >= 0) ||
                    (!call && LocalFnsAt(an, *loc.fi, occ.start, id->name).empty() &&
                     ast.LookupFunctions(id->name, id->ns).empty() && b && !(b->flags & BF_PROPERTY)))
                    modifiers = SM_DEFAULTLIBRARY;
                return ST_FUNCTION;
            }
            if (ast.LookupEnum(id->name, id->ns)) return ST_ENUM;
            if (ast.LookupStruct(id->name, id->ns)) return ST_STRUCT;
            return -1;
        }
        case Occurrence::DOT: {
            auto d = Is<Dot>(occ.node);
            if (auto cd = ResolvedDot(an, occ)) {
                if (cd->variantconst) return ST_ENUMMEMBER;
                if (cd->member >= 0 && (builtindefs[cd->member].flags & BF_PROPERTY)) {
                    modifiers = SM_DEFAULTLIBRARY | SM_READONLY;
                    return ST_PROPERTY;
                }
                if (cd->fieldidx >= 0) return ST_PROPERTY;
            }
            if (occ.callee) {
                auto call = ResolvedCall(loc, occ);
                if ((call && call->builtin >= 0) || (!call && ResolveUfcs(loc, occ.start, d).builtin))
                    modifiers = SM_DEFAULTLIBRARY;
                return ST_METHOD;
            }
            if (ResolveDotProperty(an, d))
                modifiers = SM_DEFAULTLIBRARY | SM_READONLY;
            return ST_PROPERTY;
        }
    }
    return -1;
}

// A semantic token in protocol coordinates, collected before the delta
// encoding so the occurrence tokens and the GLSL ones can be sorted together.
struct FileSemanticToken {
    int64_t line = 0, character = 0, length = 0;
    int type = 0, modifiers = 0;
};

inline void AddFileSemanticToken(vector<FileSemanticToken> &out, const TextIndex &text,
                                 size_t start, size_t end, int type, int modifiers) {
    if (start >= end || end > text.text.size()) return;
    auto [line, character] = text.PositionOf(start);
    auto ltext = text.LineText(line);
    auto startbyte = start - text.linestarts[(size_t)line];
    auto length = ProtocolCol(ltext, startbyte + (end - start)) - character;
    if (length <= 0) return;
    out.push_back({ line, character, length, type, modifiers });
}

// A token may cover several lines (a GLSL block comment); LSP semantic tokens
// are single-line, so split it at the line ends.
inline void AddShaderSemanticToken(vector<FileSemanticToken> &out, const TextIndex &text,
                                   size_t start, size_t end, int type, int modifiers) {
    while (start < end) {
        auto line = text.LineOf(start);
        auto lineend = text.linestarts[(size_t)line] + text.LineText(line).size();
        if (start >= lineend) {
            if (line + 1 >= text.Lines()) break;
            start = text.linestarts[(size_t)line + 1];
            continue;
        }
        auto segend = min(end, lineend);
        AddFileSemanticToken(out, text, start, segend, type, modifiers);
        if (segend >= end) break;
        if (line + 1 >= text.Lines()) break;
        start = text.linestarts[(size_t)line + 1];
    }
}

// The source bytes of a normal Goose string, after its escapes, with the
// source offset of each decoded byte boundary. Raw """ strings need no map.
inline void DecodeGooseString(string_view raw, size_t base, string &out, vector<size_t> &bounds) {
    out.clear();
    out.reserve(raw.size());
    bounds.clear();
    bounds.reserve(raw.size() + 1);
    bounds.push_back(base);
    for (size_t i = 0; i < raw.size();) {
        auto c = raw[i++];
        if (c == '\\' && i < raw.size()) {
            auto e = raw[i++];
            auto hex = [](char h) { return h <= '9' ? h - '0' : (h | 0x20) - 'a' + 10; };
            if (e == 'x' && i + 1 < raw.size() && isxdigit((uint8_t)raw[i]) &&
                isxdigit((uint8_t)raw[i + 1])) {
                out += (char)(hex(raw[i]) * 16 + hex(raw[i + 1]));
                i += 2;
            } else {
                switch (e) {
                    case 'n': out += '\n'; break;
                    case 't': out += '\t'; break;
                    case 'r': out += '\r'; break;
                    case '0': out += '\0'; break;
                    default: out += e; break;
                }
            }
        } else {
            out += c;
        }
        bounds.push_back(base + i);
    }
}

inline bool ShaderSemanticType(ShaderTokenKind kind, int &type, int &modifiers) {
    modifiers = 0;
    switch (kind) {
        case SH_KEYWORD: type = ST_KEYWORD; return true;
        case SH_TYPE: type = ST_TYPE; return true;
        case SH_TYPE_BUILTIN: type = ST_TYPE; modifiers = SM_DEFAULTLIBRARY; return true;
        case SH_FUNCTION: type = ST_FUNCTION; return true;
        case SH_FUNCTION_BUILTIN:
            type = ST_FUNCTION;
            modifiers = SM_DEFAULTLIBRARY;
            return true;
        case SH_VARIABLE: type = ST_VARIABLE; return true;
        case SH_PROPERTY: type = ST_PROPERTY; return true;
        case SH_NUMBER: type = ST_NUMBER; return true;
        case SH_COMMENT: type = ST_COMMENT; return true;
        case SH_STRING: type = ST_STRING; return true;
        case SH_PREPROC: case SH_MACRO: type = ST_MACRO; return true;
        case SH_OPERATOR: type = ST_OPERATOR; return true;
        default: return false;
    }
}

// The literal initializer of a string variable, when the declaration has one
// directly. A chain through another name is not followed.
inline const StrLit *ShaderStringInit(const VarDecl *decl, const VarDef *vd, string_view name) {
    if (!decl || decl->isvar) return nullptr;
    size_t index = decl->names.size();
    if (vd)
        for (size_t i = 0; i < decl->defs.size() && i < decl->names.size(); i++)
            if (decl->defs[i] == vd) {
                index = i;
                break;
            }
    if (index >= decl->names.size())
        for (size_t i = 0; i < decl->names.size(); i++)
            if (decl->names[i] == name) {
                index = i;
                break;
            }
    if (index >= decl->names.size()) return nullptr;
    if (decl->inits.size() == decl->names.size()) return Is<StrLit>(decl->inits[index]);
    if (decl->names.size() == 1 && decl->inits.size() == 1) return Is<StrLit>(decl->inits[0]);
    return nullptr;
}

// The string literal a variable passed to embed_shader names, when its
// declaration initializes it with one directly. Both a global and a local
// declaration count; the language's checker currently takes only globals,
// but the local source is still colored while that error is reported.
inline const StrLit *ShaderVariableLiteral(const Located &loc, const Ident *id, size_t offset) {
    auto &an = *loc.an;
    auto &ast = *an.ast;
    if (auto resolved = an.Find(id, [](const Node *n) {
            auto x = Is<Ident>(n);
            return x && x->vdef;
        })) {
        auto vd = Is<Ident>(resolved)->vdef;
        if (auto lit = ShaderStringInit(an.VarDeclOf(vd), vd, id->name)) return lit;
    }
    for (auto sf : FunctionsAround(an, *loc.fi, offset)) {
        if (!sf->body) continue;
        const StrLit *found = nullptr;
        size_t best = 0;
        function<void(Node *)> walk = [&](Node *n) {
            if (!n) return;
            if (auto decl = Is<VarDecl>(n); decl && !decl->isvar) {
                auto [s, e] = ExtentIn(*loc.fi, decl->line, decl->end);
                if (s >= 0 && (size_t)s < offset && (!found || (size_t)s > best))
                    for (size_t i = 0; i < decl->names.size(); i++)
                        if (decl->names[i] == id->name) {
                            if (auto lit = ShaderStringInit(decl, nullptr, id->name)) {
                                found = lit;
                                best = (size_t)s;
                            }
                            break;
                        }
            }
            n->Children(walk);
        };
        walk(sf->body);
        if (found) return found;
    }
    if (auto decl = ast.LookupGlobal(id->name, id->ns))
        if (auto lit = ShaderStringInit(decl, nullptr, id->name)) return lit;
    return nullptr;
}

// The GLSL tokens inside the string arguments of the file's embed_shader
// calls, whether written at the call or through a variable whose initializer
// is a string literal. The one-argument file form is not source and is left
// alone.
inline void ShaderSemanticTokens(const Located &loc, vector<FileSemanticToken> &out) {
    auto &an = *loc.an;
    auto &f = *loc.fi;
    auto &text = f.text.text;
    set<size_t> seen_literals;
    auto highlight = [&](const StrLit *lit) {
        auto [s64, e64] = ExtentIn(f, lit->line, lit->end);
        if (s64 < 0) return;
        auto s = (size_t)s64, e = (size_t)e64;
        if (e < s + 2 || e > text.size() || !seen_literals.insert(s).second) return;
        auto raw = string_view(text).substr(s, e - s);
        if (raw.front() != '"') return;
        vector<ShaderToken> tokens;
        if (raw.size() >= 6 && raw.substr(0, 3) == "\"\"\"" &&
            raw.substr(raw.size() - 3) == "\"\"\"") {
            TokenizeShader(raw.substr(3, raw.size() - 6), tokens);
            for (auto &tok : tokens) {
                int type, modifiers;
                if (!ShaderSemanticType(tok.kind, type, modifiers)) continue;
                AddShaderSemanticToken(out, f.text, s + 3 + tok.start, s + 3 + tok.end, type, modifiers);
            }
        } else if (raw.back() == '"') {
            string decoded;
            vector<size_t> bounds;
            DecodeGooseString(raw.substr(1, raw.size() - 2), s + 1, decoded, bounds);
            TokenizeShader(decoded, tokens);
            for (auto &tok : tokens) {
                int type, modifiers;
                if (!ShaderSemanticType(tok.kind, type, modifiers)) continue;
                AddShaderSemanticToken(out, f.text, bounds[tok.start], bounds[tok.end], type, modifiers);
            }
        }
    };
    for (auto &span : f.calls) {
        if (!span.call) continue;
        auto id = Is<Ident>(span.call->callee);
        if (!id || LeafOf(id->name) != "embed_shader") continue;
        auto resolved = an.Find(span.call, [](const Node *n) {
            auto c = Is<Call>(n);
            return c && c->builtin == B_EMBED_SHADER;
        });
        if (!resolved) continue;
        auto &c = *span.call;
        if (c.args.size() < 2) continue;
        for (size_t i = 1; i < c.args.size(); i++) {
            const StrLit *lit = Is<StrLit>(c.args[i]);
            if (!lit)
                if (auto var = Is<Ident>(c.args[i])) {
                    auto [s, e] = ExtentIn(f, var->line, var->end);
                    if (s >= 0) lit = ShaderVariableLiteral(loc, var, (size_t)s);
                }
            if (!lit) continue;
            highlight(lit);
        }
    }
}

inline bool SemanticTokens(Workspace &ws, const Json &params, JsonOut &j) {
    Located loc;
    if (!Locate(ws, params, loc, false)) return false;
    auto &f = *loc.fi;
    vector<FileSemanticToken> tokens;
    for (auto &occ : f.occs) {
        int modifiers;
        auto type = SemanticTokenOf(loc, occ, modifiers);
        if (type < 0) continue;
        AddFileSemanticToken(tokens, f.text, occ.start, occ.start + occ.len, type, modifiers);
    }
    ShaderSemanticTokens(loc, tokens);
    stable_sort(tokens.begin(), tokens.end(), [](const FileSemanticToken &a, const FileSemanticToken &b) {
        return a.line != b.line ? a.line < b.line : a.character < b.character;
    });
    j.BeginObject();
    j.Key("data");
    j.BeginArray();
    int64_t lastline = 0, lastchar = 0;
    for (auto &t : tokens) {
        auto line = t.line, character = t.character;
        j.Int(line - lastline);
        j.Int(line == lastline ? character - lastchar : character);
        j.Int(t.length);
        j.Int(t.type);
        j.Int(t.modifiers);
        lastline = line;
        lastchar = character;
    }
    j.EndArray();
    j.EndObject();
    return true;
}

// --- signature help --------------------------------------------------------------------

// The end of the comment or literal that starts at text[i], or i where none
// does, as the lexer reads them: a line comment up to its newline, a block
// comment with the ones nested in it, a triple-quoted string, and a string
// or character literal with `\` escapes, which ends at its line. One left
// open runs to the end of the text. Signature help and hover
// (InCommentOrLiteral) both skip comments and literals with it.
inline size_t SkipCommentOrLiteral(string_view text, size_t i) {
    if (text.substr(i, 2) == "//") {
        auto e = text.find('\n', i);
        return e == string_view::npos ? text.size() : e;
    }
    if (text.substr(i, 2) == "/*") {
        auto nesting = 0;
        for (auto j = i; j + 1 < text.size(); j++) {
            if (text.substr(j, 2) == "/*") {
                nesting++;
                j++;
            } else if (text.substr(j, 2) == "*/") {
                j++;
                if (!--nesting) return j + 1;
            }
        }
        return text.size();
    }
    if (text.substr(i, 3) == "\"\"\"") {
        auto e = text.find("\"\"\"", i + 3);
        return e == string_view::npos ? text.size() : e + 3;
    }
    if (i < text.size() && (text[i] == '"' || text[i] == '\'')) {
        auto j = i + 1;
        for (; j < text.size() && text[j] != text[i] && text[j] != '\n'; j++)
            if (text[j] == '\\') j++;
        return j < text.size() && text[j] == text[i] ? j + 1 : min(j, text.size());
    }
    return i;
}

inline void WriteSignature(JsonOut &j, const SFunction *sf) {
    j.BeginObject();
    j.Member("label", FnHeader(sf));
    if (!sf->doc.empty()) {
        j.Key("documentation");
        j.BeginObject();
        j.Member("kind", "markdown");
        j.Member("value", DocText(sf->doc));
        j.EndObject();
    }
    j.Key("parameters");
    j.BeginArray();
    for (auto &p : sf->params) {
        j.BeginObject();
        auto label = string(p.name);
        if (p.type) Append(label, ": ", TypeText(p.type));
        j.Member("label", label);
        j.EndObject();
    }
    j.EndArray();
    j.EndObject();
}

inline void WriteBuiltinSignature(JsonOut &j, const ParsedBuiltinForm &f, const char *doc) {
    j.BeginObject();
    j.Member("label", BuiltinFormHeader(f));
    if (doc && *doc) {
        j.Key("documentation");
        j.BeginObject();
        j.Member("kind", "markdown");
        j.Member("value", doc);
        j.EndObject();
    }
    j.Key("parameters");
    j.BeginArray();
    for (int i = 0; i < f.nparams; i++) {
        j.BeginObject();
        j.Member("label", f.params[i]);
        j.EndObject();
    }
    j.EndArray();
    j.EndObject();
}

inline bool SignatureHelp(Workspace &ws, const Json &params, JsonOut &j) {
    Located loc;
    if (!Locate(ws, params, loc)) return false;
    auto &an = *loc.an;
    auto &ast = *an.ast;
    auto &text = loc.fi->text.text;
    // The innermost call around the position whose arguments it is in.
    const CallSpan *span = nullptr;
    size_t paren = 0;
    for (auto &c : loc.fi->calls) {
        if (c.start > loc.offset) break;
        if (loc.offset > c.end) continue;
        auto p = text.find('(', c.start);
        if (p == string_view::npos || p >= loc.offset || p > c.end) continue;
        if (!span || c.start >= span->start) {
            span = &c;
            paren = p;
        }
    }
    if (!span) return false;
    // The active parameter: the commas at depth 0 before the position,
    // those in literals and comments left out.
    auto active = 0;
    auto depth = 0;
    auto end = min(loc.offset, text.size());
    auto before = string_view(text).substr(0, end);
    for (auto i = paren + 1; i < end; i++) {
        auto c = text[i];
        if (auto e = SkipCommentOrLiteral(before, i); e != i) {
            i = e - 1;
        } else if (c == '(' || c == '[' || c == '{') {
            depth++;
        } else if (c == ')' || c == ']' || c == '}') {
            depth--;
        } else if (c == ',' && depth == 0) {
            // A type argument list such as Pair<A, B> also has commas at
            // this depth. Only a comma past the argument can separate it.
            auto &args = span->call->args;
            if ((size_t)active < args.size() &&
                NodeExtent(*loc.fi, args[(size_t)active]).second > (int64_t)i)
                continue;
            active++;
        }
    }
    vector<SFunction *> fns;
    const BuiltinDef *b = nullptr;
    auto ufcs = false;
    if (auto id = Is<Ident>(span->call->callee)) {
        fns = LocalFnsAt(an, *loc.fi, span->start, id->name);
        if (fns.empty()) fns = ast.LookupFunctions(id->name, id->ns);
        b = LookupBuiltin(GlobalLeaf(id->name));
        if (b && (b->flags & BF_PROPERTY)) b = nullptr;
    } else if (auto d = Is<Dot>(span->call->callee)) {
        ufcs = true;
        if (auto bc = ResolvedBuiltinCall(an, span->call)) {
            b = &BuiltinByKind(bc->builtin);
        } else {
            auto u = ResolveUfcs(loc, span->start, d);
            fns = std::move(u.fns);
            b = u.builtin;
        }
    } else {
        return false;
    }
    if (fns.empty() && !b) return false;
    struct SigMeta {
        bool variadic = false;
        int nparams = 0;
    };
    vector<SigMeta> sigs;
    j.BeginObject();
    j.Key("signatures");
    j.BeginArray();
    for (auto sf : fns) {
        WriteSignature(j, sf);
        sigs.push_back({ false, (int)sf->params.size() });
    }
    auto builtin_base = (int)sigs.size();
    if (b) {
        const auto &doc = BuiltinDocByKind(b->kind);
        ParsedBuiltinForm forms[2];
        int nforms = 0;
        ParseBuiltinForms(doc.forms, forms, nforms);
        for (int i = 0; i < nforms; i++) {
            const auto &f = forms[i];
            WriteBuiltinSignature(j, f, doc.doc);
            sigs.push_back({ f.variadic, f.nparams });
        }
    }
    j.EndArray();
    size_t nargs = max(span->call->ArgNodes().size(),
                       active > 0 ? (size_t)(active + 1 + (ufcs ? 1 : 0)) : (ufcs ? (size_t)1 : (size_t)0));
    auto activesig = 0;
    if (auto resolved = SpecializedCall(an, span->call)) {
        for (size_t i = 0; i < fns.size(); i++)
            if (fns[i] == resolved->spec->sf) activesig = (int)i;
    } else if (b && (ResolvedBuiltinCall(an, span->call) || fns.empty())) {
        const auto &doc = BuiltinDocByKind(b->kind);
        ParsedBuiltinForm forms[2];
        int nforms = 0;
        ParseBuiltinForms(doc.forms, forms, nforms);
        activesig = builtin_base;
        for (int i = 0; i < nforms; i++) {
            const auto &f = forms[i];
            if (nargs >= (size_t)f.minargs && nargs <= (size_t)f.maxargs) {
                activesig = builtin_base + i;
                break;
            }
        }
    }
    auto activeparam = active + (ufcs ? 1 : 0);
    if (activesig >= 0 && activesig < (int)sigs.size() && sigs[(size_t)activesig].variadic &&
        sigs[(size_t)activesig].nparams > 0 && activeparam >= sigs[(size_t)activesig].nparams)
        activeparam = sigs[(size_t)activesig].nparams - 1;
    j.Member("activeSignature", (int64_t)activesig);
    j.Member("activeParameter", (int64_t)activeparam);
    j.EndObject();
    return true;
}

// --- references and rename -----------------------------------------------------------

// Every occurrence that resolves to the declaration whose name is at
// `target` in the located analysis, the declaration's own among them, file
// by file, in every program reaching the declaration's file: the analysis
// of each root that has the file with the located analysis's text, the
// configured roots first. Another program may reach files the located one
// does not, and resolve a use in a file both reach that the located one
// does not (in a generic function only it instantiates). A file is read in
// the analyses that have the text the first one reaching it has, so that
// the places they find agree; a place two of them find is given twice.
inline void ReferencesTo(Workspace &ws, const Located &loc, const Place &target,
                         const function<void(const Analysis &, const FileIndex &, const Occurrence &)> &f) {
    auto key = PathKey(loc.an->ast->sources[(size_t)target.fileidx].first);
    auto text = loc.an->files[(size_t)target.fileidx].text.text;
    auto targetleaf = target.start + target.len <= text.size()
                          ? LeafOf(text.substr(target.start, target.len)) : string_view {};
    map<string, string_view> texts;     // By URI: the first analysis's text of the file.
    for (auto configured : { true, false })
        for (auto &r : ws.roots) {
            if (r->configured != configured || !r->analysis) continue;
            auto &an = *r->analysis;
            auto fileidx = an.FileOf(key);
            if (fileidx < 0 || an.files[(size_t)fileidx].text.text != text) continue;
            for (auto &fi : an.files) {
                auto [it, first] = texts.insert({ fi.uri, fi.text.text });
                if (!first && it->second != fi.text.text) continue;
                Located at { &an, &fi, 0 };
                for (auto &occ : fi.occs) {
                    if (!targetleaf.empty() && LeafOf(occ.name) != targetleaf) continue;
                    auto p = DefinitionOf(at, occ);
                    if (p.Known() && p.fileidx == fileidx && p.start == target.start) f(an, fi, occ);
                }
            }
        }
}

inline bool References(Workspace &ws, const Json &params, JsonOut &j) {
    Located loc;
    if (!Locate(ws, params, loc)) return false;
    auto occ = loc.fi->At(loc.offset);
    if (!occ) return false;
    auto target = DefinitionOf(loc, *occ);
    if (!target.Known()) return false;
    auto context = params.Get("context");
    auto withdecl = JsonBool(context ? context->Get("includeDeclaration") : nullptr);
    j.BeginArray();
    set<pair<string, size_t>> seen;     // By URI and start.
    ReferencesTo(ws, loc, target, [&](const Analysis &, const FileIndex &f, const Occurrence &o) {
        if ((withdecl || !o.IsDeclaration()) && seen.insert({ f.uri, o.start }).second)
            WriteLocation(j, f, o.start, o.start + o.len);
    });
    j.EndArray();
    return true;
}

inline bool IsKeyword(string_view s) {
    return LookupKeyword(s) != T_IDENT;
}

inline bool IsIdentifier(string_view s) {
    if (s.empty() || !IsIdentStart(s[0])) return false;
    for (auto c : s) if (!IsIdentCont(c)) return false;
    return true;
}

// Whether an occurrence that resolves to no declaration names a builtin:
// a call of one, a builtin member, or a name that is nothing else.
inline bool IsBuiltinUse(const Located &loc, const Occurrence &occ) {
    if (occ.kind == Occurrence::IDENT) {
        if (occ.callee)
            if (auto call = ResolvedCall(loc, occ); call && call->builtin >= 0) return true;
        auto b = LookupBuiltin(GlobalLeaf(Is<Ident>(occ.node)->name));
        return b && !(b->flags & BF_PROPERTY);
    }
    if (occ.kind == Occurrence::DOT) {
        auto c = loc.an->Find(occ.node, [](const Node *n) {
            auto x = Is<Dot>(n);
            return x && x->member >= 0;
        });
        if (c) return true;
        auto d = Is<Dot>(occ.node);
        if (occ.callee) {
            if (auto call = ResolvedCall(loc, occ)) return call->builtin >= 0;
            return ResolveUfcs(loc, occ.start, d).builtin != nullptr;
        }
        return ResolveDotProperty(*loc.an, d) != nullptr;
    }
    return false;
}

// The identifier around an offset, for a position on a keyword.
inline string_view WordAt(const TextIndex &t, size_t offset) {
    auto text = t.text;
    auto s = min(offset, text.size());
    while (s > 0 && IsIdentCont(text[s - 1])) s--;
    auto e = s;
    while (e < text.size() && IsIdentCont(text[e])) e++;
    return text.substr(s, e - s);
}

// The edits renaming what is at the position, as a WorkspaceEdit: the leaf
// of each spelling (`ns::name` keeps its qualifier) and the declaration's
// name. False with the reason where the name cannot be renamed: a keyword,
// a builtin, a name the compiler synthesized, or one with no declaration.
// The occurrence at a position, or the one ending there: an editor puts
// the cursor after a name as often as in it.
inline const Occurrence *OccurrenceAt(const Located &loc) {
    if (auto occ = loc.fi->At(loc.offset)) return occ;
    return loc.offset ? loc.fi->At(loc.offset - 1) : nullptr;
}

// What a rename at the located position would rename: the occurrence there
// and its declaration's place. False with the reason where it cannot be
// renamed, the checks of Rename that need no new name, which
// `textDocument/prepareRename` makes before the editor asks for one.
inline bool RenameTarget(const Located &loc, const Occurrence *&occ, Place &target, string &error) {
    occ = OccurrenceAt(loc);   // In the name, or just after it.
    if (!occ) {
        auto word = WordAt(loc.fi->text, loc.offset);
        error = IsKeyword(word) ? cat("'", word, "' is a keyword") : "there is no name to rename here";
        return false;
    }
    auto leaf = LeafOf(occ->name);
    target = DefinitionOf(loc, *occ);
    if (!target.Known()) {
        error = IsBuiltinUse(loc, *occ) ? cat("'", leaf, "' is a builtin")
                                        : cat("'", leaf, "' has no declaration to rename");
        return false;
    }
    // The declaration must spell the name; a binding the compiler
    // synthesized, such as a block's implicit `it`, has none to edit.
    auto &tf = loc.an->files[(size_t)target.fileidx];
    if (tf.text.text.substr(target.start, target.len) != leaf) {
        error = cat("'", leaf, "' is a name the compiler gives, not one declared");
        return false;
    }
    return true;
}

inline bool Rename(Workspace &ws, const Json &params, JsonOut &j, string &error) {
    Located loc;
    if (!Locate(ws, params, loc)) {
        error = "the file has not been analyzed yet";
        return false;
    }
    auto newname = JsonStr(params.Get("newName"));
    if (!IsIdentifier(newname) || IsKeyword(newname)) {
        error = cat("'", newname, "' is not a name a declaration can have");
        return false;
    }
    const Occurrence *occ;
    Place target;
    if (!RenameTarget(loc, occ, target, error)) return false;
    auto leaf = LeafOf(occ->name);
    auto &tf = loc.an->files[(size_t)target.fileidx];
    // By URI: the file as an analysis reaching it has it, and the places.
    map<string, pair<const FileIndex *, set<pair<size_t, size_t>>>> edits;
    ReferencesTo(ws, loc, target, [&](const Analysis &, const FileIndex &f, const Occurrence &o) {
        auto &[file, places] = edits[f.uri];
        file = &f;
        places.insert({ o.start + (o.name.size() - LeafOf(o.name).size()), o.start + o.len });
    });
    auto declaration = tf.At(target.start);
    auto local = declaration && (declaration->kind == Occurrence::LOCAL ||
        declaration->kind == Occurrence::PARAM || declaration->kind == Occurrence::BINDER);
    // File-wide checks conservatively catch shadowing and capture.
    if (newname != leaf) for (auto &root : ws.roots) {
        if (!root->analysis) continue;
        for (auto &f : root->analysis->files) {
            if (local && f.uri != tf.uri) continue;
            for (auto &o : f.occs)
                if (LeafOf(o.name) == newname &&
                    (edits.count(f.uri) || (o.IsDeclaration() && o.kind != Occurrence::LOCAL &&
                        o.kind != Occurrence::PARAM && o.kind != Occurrence::BINDER &&
                        o.kind != Occurrence::GENERIC))) {
                    error = cat("'", newname, "' is already used at ", f.uri, ":",
                                f.text.LineOf(o.start) + 1,
                                "; renaming could change what it refers to");
                    return false;
                }
        }
    }
    j.BeginObject();
    j.Key("changes");
    j.BeginObject();
    for (auto &[uri, edit] : edits) {
        auto &[file, places] = edit;
        j.Key(uri);
        j.BeginArray();
        for (auto &[start, end] : places) {
            j.BeginObject();
            j.Key("range");
            WriteRange(j, file->text, start, end);
            j.Member("newText", newname);
            j.EndObject();
        }
        j.EndArray();
    }
    j.EndObject();
    j.EndObject();
    return true;
}

// --- call hierarchy -----------------------------------------------------------------

// The program's function declarations, nested ones among them, each with
// its extent in its file.
struct FnExtent {
    const FnDecl *fd = nullptr;
    size_t start = 0, end = 0;
};

inline vector<FnExtent> FnExtents(const Analysis &an) {
    vector<FnExtent> fns;
    function<void(const Node *)> walk = [&](const Node *n) {
        if (!n) return;
        if (auto fd = Is<FnDecl>(n)) {
            auto fileidx = fd->line.fileidx;
            if (fileidx >= 0 && fileidx < (int)an.files.size()) {
                auto extent = ExtentOf(an.files[(size_t)fileidx], fd);
                fns.push_back({ fd, extent.first, extent.second });
            }
            walk(fd->sf->body);
            return;
        }
        n->Children([&](Node *ch) { walk(ch); });
    };
    for (auto d : an.ast->topdecls) walk(d);
    return fns;
}

// The innermost function declared around an offset in a file, if any: the
// one a call there is made in.
inline const FnExtent *EnclosingFn(const vector<FnExtent> &fns, int fileidx, size_t offset) {
    const FnExtent *found = nullptr;
    for (auto &f : fns)
        if (f.fd->line.fileidx == fileidx && f.start <= offset && offset < f.end &&
            (!found || f.start >= found->start))
            found = &f;
    return found;
}

// The declaration of the function whose name is at a place, if any.
inline const FnExtent *FnAtPlace(const Analysis &an, const vector<FnExtent> &fns, const Place &p) {
    for (auto &f : fns) {
        auto at = PlaceOfFn(an, f.fd->sf);
        if (at.Known() && at.fileidx == p.fileidx && at.start == p.start) return &f;
    }
    return nullptr;
}

// A CallHierarchyItem: the function's declaration as its range, its name as
// the selection range, which a later request finds it by.
inline void WriteCallItem(JsonOut &j, const Analysis &an, const FnExtent &f) {
    auto sf = f.fd->sf;
    auto &file = an.files[(size_t)f.fd->line.fileidx];
    auto name = PlaceOfFn(an, sf);
    j.BeginObject();
    j.Member("name", sf->name);
    j.Member("kind", (int64_t)SK_FUNCTION);
    j.Member("detail", FnHeader(sf));
    j.Member("uri", file.uri);
    j.Key("range");
    WriteRange(j, file.text, f.start, f.end);
    j.Key("selectionRange");
    if (name.Known() && name.fileidx == f.fd->line.fileidx) WriteRange(j, file.text, name.start, name.start + name.len);
    else WriteRange(j, file.text, f.start, f.start);
    j.EndObject();
}

// The function an occurrence's name resolves to, where it is a call's callee.
inline const FnExtent *CalleeAt(const Located &at, const vector<FnExtent> &fns, const Occurrence &occ) {
    if (!occ.callee) return nullptr;
    auto p = DefinitionOf(at, occ);
    return p.Known() ? FnAtPlace(*at.an, fns, p) : nullptr;
}

// textDocument/prepareCallHierarchy: the function named at the position, its
// declaration or a use of it.
inline bool PrepareCallHierarchy(Workspace &ws, const Json &params, JsonOut &j) {
    Located loc;
    if (!Locate(ws, params, loc)) return false;
    auto occ = loc.fi->At(loc.offset);
    if (!occ) return false;
    auto target = DefinitionOf(loc, *occ);
    if (!target.Known()) return false;
    auto fns = FnExtents(*loc.an);
    auto f = FnAtPlace(*loc.an, fns, target);
    if (!f) return false;
    j.BeginArray();
    WriteCallItem(j, *loc.an, *f);
    j.EndArray();
    return true;
}

// The function a CallHierarchyItem is, found again by its selection range in
// the analysis answering for its file now.
inline const FnExtent *FnOfItem(Workspace &ws, const Json &params, Located &loc, vector<FnExtent> &fns) {
    auto item = params.Get("item");
    auto sel = item ? item->Get("selectionRange") : nullptr;
    auto start = sel ? sel->Get("start") : nullptr;
    auto uri = JsonStr(item ? item->Get("uri") : nullptr);
    if (!start || uri.empty()) return nullptr;
    int fileidx;
    if (!ws.Locate(PathKey(PathOfUri(uri)), loc.an, fileidx)) return nullptr;
    loc.fi = &loc.an->files[(size_t)fileidx];
    loc.offset = loc.fi->text.OffsetOfPosition(JsonInt(start->Get("line")), JsonInt(start->Get("character")));
    fns = FnExtents(*loc.an);
    auto occ = loc.fi->At(loc.offset);
    if (!occ) return nullptr;
    auto target = DefinitionOf(loc, *occ);
    return target.Known() ? FnAtPlace(*loc.an, fns, target) : nullptr;
}

// Calls grouped by the function at their other end, in the order first met:
// each with the ranges of the callee's name in the caller. The function is
// one of an analysis's, which the analyses of the other programs reaching
// its file have at the same place.
struct CallGroup {
    const Analysis *an = nullptr;
    const FnExtent *fn = nullptr;
    const FileIndex *file = nullptr;
    vector<pair<size_t, size_t>> ranges;
};

inline void WriteCallGroups(JsonOut &j, const vector<CallGroup> &groups, const char *key) {
    j.BeginArray();
    for (auto &g : groups) {
        j.BeginObject();
        j.Key(key);
        WriteCallItem(j, *g.an, *g.fn);
        j.Key("fromRanges");
        j.BeginArray();
        for (auto &r : g.ranges) WriteRange(j, g.file->text, r.first, r.second);
        j.EndArray();
        j.EndObject();
    }
    j.EndArray();
}

inline void AddCall(vector<CallGroup> &groups, const Analysis &an, const FnExtent *fn, const FileIndex &file,
                    const Occurrence &occ) {
    auto &uri = an.files[(size_t)fn->fd->line.fileidx].uri;
    auto it = find_if(groups.begin(), groups.end(), [&](const CallGroup &g) {
        return g.fn->start == fn->start && g.an->files[(size_t)g.fn->fd->line.fileidx].uri == uri;
    });
    if (it == groups.end()) it = groups.insert(groups.end(), CallGroup { &an, fn, &file, {} });
    pair<size_t, size_t> range { occ.start, occ.start + occ.len };
    if (find(it->ranges.begin(), it->ranges.end(), range) == it->ranges.end()) it->ranges.push_back(range);
}

// callHierarchy/incomingCalls: the calls of the item's function, in every
// program reaching it (ReferencesTo), by the function each is made in (a
// call in a global's initializer is in none).
inline bool IncomingCalls(Workspace &ws, const Json &params, JsonOut &j) {
    Located loc;
    vector<FnExtent> fns;
    auto target = FnOfItem(ws, params, loc, fns);
    if (!target) return false;
    map<const Analysis *, vector<FnExtent>> callers;   // Each analysis's functions.
    vector<CallGroup> groups;
    ReferencesTo(ws, loc, PlaceOfFn(*loc.an, target->fd->sf),
                 [&](const Analysis &an, const FileIndex &f, const Occurrence &o) {
        if (!o.callee) return;
        auto it = callers.find(&an);
        if (it == callers.end()) it = callers.emplace(&an, FnExtents(an)).first;
        if (auto caller = EnclosingFn(it->second, f.fileidx, o.start)) AddCall(groups, an, caller, f, o);
    });
    WriteCallGroups(j, groups, "from");
    return true;
}

// callHierarchy/outgoingCalls: the functions the item's function calls, its
// nested functions' calls left to them, by callee; the ranges are in the
// item's file.
inline bool OutgoingCalls(Workspace &ws, const Json &params, JsonOut &j) {
    Located loc;
    vector<FnExtent> fns;
    auto target = FnOfItem(ws, params, loc, fns);
    if (!target) return false;
    auto &an = *loc.an;
    auto &file = an.files[(size_t)target->fd->line.fileidx];
    Located at { &an, &file, 0 };
    vector<CallGroup> groups;
    for (auto &o : file.occs) {
        if (o.start < target->start || o.start >= target->end) continue;
        if (EnclosingFn(fns, file.fileidx, o.start) != target) continue;
        if (auto callee = CalleeAt(at, fns, o)) AddCall(groups, an, callee, file, o);
    }
    WriteCallGroups(j, groups, "to");
    return true;
}

// --- inlay hints ----------------------------------------------------------------------

// LSP InlayHintKind.
enum InlayHintKind { IH_TYPE = 1, IH_PARAMETER = 2 };

// Where a node's tokens start: the earliest place in it, which for a node
// anchored at its operator lies in its left operand. Clones are left out:
// a global's initializer, checked in place, holds the defaults the check
// filled in, which are written elsewhere.
inline int64_t StartOf(const FileIndex &f, const Node *n) {
    int64_t start = -1;
    function<void(const Node *)> walk = [&](const Node *c) {
        if (!c || c->origin || c->line.fileidx != f.fileidx || c->line.line <= 0) return;
        auto s = f.text.OffsetOf(c->line.line, c->line.col);
        if (s >= 0 && (start < 0 || s < start)) start = s;
        c->Children([&](Node *ch) { walk(ch); });
    };
    walk(n);
    return start;
}

inline void WriteInlayHint(JsonOut &j, const TextIndex &t, size_t offset, const string &label, int kind,
                           bool padright) {
    j.BeginObject();
    j.Key("position");
    WritePosition(j, t, offset);
    j.Member("label", label);
    j.Member("kind", (int64_t)kind);
    if (padright) j.Member("paddingRight", true);
    j.EndObject();
}

// The hints in the requested range: the type of each `let` or `var`
// without one written, after its name, where the specializations agree on
// it; and the parameter's name before each argument of a call resolved to
// a function, but for an argument that is that name itself.
inline bool InlayHints(Workspace &ws, const Json &params, JsonOut &j) {
    Located loc;
    if (!Locate(ws, params, loc, false)) return false;
    auto &an = *loc.an;
    auto &f = *loc.fi;
    size_t from = 0, to = f.text.text.size();
    if (auto range = params.Get("range")) {
        if (auto s = range->Get("start")) from = f.text.OffsetOfPosition(JsonInt(s->Get("line")), JsonInt(s->Get("character")));
        if (auto e = range->Get("end")) to = f.text.OffsetOfPosition(JsonInt(e->Get("line")), JsonInt(e->Get("character")));
    }
    j.BeginArray();
    for (auto &occ : f.occs) {
        if (occ.start > to) break;
        if (occ.start + occ.len < from) continue;
        if (occ.kind != Occurrence::LOCAL && occ.kind != Occurrence::GLOBAL) continue;
        auto vd = Is<VarDecl>(occ.node);
        if (vd->type) continue;
        auto i = (size_t)occ.index;
        set<string> types;
        auto unknown = false;
        auto consider = [&](const Node *n) {
            auto x = Is<VarDecl>(n);
            if (!x || x->defs.size() <= i || !x->defs[i] || !x->defs[i]->type) return;
            auto t = x->defs[i]->type;
            // What an exemplar knows only as `?` (TypeCheck::OpaqueMember).
            unknown = unknown || (IsOpaque(t) && t->named->name == "?");
            types.insert(TypeText(t));
        };
        consider(occ.node);
        if (auto it = an.clones.find(occ.node); it != an.clones.end()) for (auto c : it->second) consider(c);
        if (types.size() != 1 || unknown) continue;
        WriteInlayHint(j, f.text, occ.start + occ.len, cat(": ", *types.begin()), IH_TYPE, false);
    }
    for (auto &span : f.calls) {
        if (span.start > to) break;
        if (span.end < from) continue;
        auto emit_param_hint = [&](Node *arg, string_view pname) {
            if (pname.empty()) return;
            if (auto id = Is<Ident>(arg); id && LeafOf(id->name) == pname) return;
            auto start = StartOf(f, arg);
            if (start < 0 || (size_t)start < span.start || (size_t)start > span.end ||
                (size_t)start < from || (size_t)start > to)
                return;
            WriteInlayHint(j, f.text, (size_t)start, cat(pname, ":"), IH_PARAMETER, true);
        };
        if (auto c = SpecializedCall(an, span.call)) {
            auto sf = c->spec->sf;
            // A UFCS call's object is the first parameter's argument. A call
            // checked in place, in a global's initializer, has the defaults of
            // the parameters it leaves out after the arguments written.
            size_t first = Is<Dot>(span.call->callee) ? 1 : 0;
            auto written = span.call->args.size() - (size_t)span.call->ndefaults;
            for (size_t i = 0; i < written && i + first < sf->params.size(); i++)
                emit_param_hint(span.call->args[i], sf->params[i + first].name);
            continue;
        }
        auto bc = ResolvedBuiltinCall(an, span.call);
        if (!bc) continue;
        size_t first = Is<Dot>(span.call->callee) ? 1 : 0;
        auto written = span.call->args.size() - (size_t)span.call->ndefaults;
        auto &bdef = BuiltinByKind(bc->builtin);
        bool skip_recv = first == 0 && (bdef.flags & BF_MEMBER);
        if (written < (skip_recv ? 3 : 2)) continue;
        ParsedBuiltinForm forms[2];
        int nforms = 0;
        ParseBuiltinForms(BuiltinDocByKind(bc->builtin).forms, forms, nforms);
        auto form = MatchBuiltinForm(forms, nforms, first + written);
        for (size_t i = skip_recv ? 1 : 0; i < written; i++) {
            if ((bc->builtin == B_THREAD_SPAWN || bc->builtin == B_THREAD_SPAWN_CONTAINED) && i + first >= 1) {
                if (bc->spec && (i + first - 1) < bc->spec->sf->params.size())
                    emit_param_hint(span.call->args[i], bc->spec->sf->params[i + first - 1].name);
            } else if (form && (int)(i + first) < form->nparams && !form->IsVariadic((int)(i + first))) {
                emit_param_hint(span.call->args[i], ParsedBuiltinForm::ParamName(form->params[i + first]));
            }
        }
    }
    j.EndArray();
    return true;
}

// --- folding ranges --------------------------------------------------------------------

// Every brace-delimited body (a block, a match, a struct literal) and
// declaration spanning more than one line, and every run of `//` comment
// lines.
inline bool FoldingRanges(Workspace &ws, const Json &params, JsonOut &j) {
    Located loc;
    if (!Locate(ws, params, loc, false)) return false;
    auto &f = *loc.fi;
    auto &t = f.text;
    set<pair<int, int>> seen;
    j.BeginArray();
    auto fold = [&](int startline, int endline, const char *kind) {
        if (endline <= startline || !seen.insert({ startline, endline }).second) return;
        j.BeginObject();
        j.Member("startLine", (int64_t)startline);
        j.Member("endLine", (int64_t)endline);
        j.Member("kind", kind);
        j.EndObject();
    };
    auto extent = [&](size_t start, size_t end) {
        end = min(end, t.text.size());
        if (end <= start) return;
        auto startline = t.LineOf(start);
        auto endline = t.LineOf(end - 1);
        // An editor folds whole lines: text after the extent on its last
        // line stays visible by ending the fold a line short.
        auto rest = t.LineText(endline).substr(min(end - t.linestarts[(size_t)endline], t.LineText(endline).size()));
        if (rest.find_first_not_of(" \t") != string_view::npos) endline--;
        fold(startline, endline, "region");
    };
    for (auto &s : f.spans)
        if (Is<Block>(s.node) || Is<MatchExpr>(s.node) || Is<StructLit>(s.node) || Is<FnDecl>(s.node) ||
            Is<StructDecl>(s.node) || Is<EnumDecl>(s.node))
            extent(s.start, s.end);
    auto runstart = -1;
    for (auto l = 0; l <= t.Lines(); l++) {
        auto line = t.LineText(l);
        auto first = line.find_first_not_of(" \t");
        auto comment = l < t.Lines() && first != string_view::npos && line.substr(first, 2) == "//";
        if (comment) {
            if (runstart < 0) runstart = l;
        } else {
            if (runstart >= 0) fold(runstart, l - 1, "comment");
            runstart = -1;
        }
    }
    j.EndArray();
    return true;
}

// --- selection ranges -------------------------------------------------------------------

// For each position, the chain of extents holding it, from the name or
// innermost node outward to the declaration.
inline bool SelectionRanges(Workspace &ws, const Json &params, JsonOut &j) {
    Located loc;
    if (!Locate(ws, params, loc, false)) return false;
    auto &f = *loc.fi;
    auto positions = params.Get("positions");
    if (!positions || positions->kind != Json::ARRAY) return false;
    j.BeginArray();
    for (auto &pos : positions->arr) {
        auto offset = f.text.OffsetOfPosition(JsonInt(pos.Get("line")), JsonInt(pos.Get("character")));
        vector<pair<size_t, size_t>> ranges;
        // The name at the position, where the occurrence's extent is not a node's own.
        if (auto occ = f.At(offset)) ranges.push_back({ occ->start, occ->start + occ->len });
        else if (auto word = WordAt(f.text, offset); !word.empty())
            ranges.push_back({ (size_t)(word.data() - f.text.text.data()), (size_t)(word.data() - f.text.text.data()) + word.size() });
        for (auto s : f.SpansAt(offset)) ranges.push_back({ s->start, s->end });
        sort(ranges.begin(), ranges.end(), [](const pair<size_t, size_t> &x, const pair<size_t, size_t> &y) {
            return x.second - x.first != y.second - y.first ? x.second - x.first < y.second - y.first : x.first < y.first;
        });
        // Innermost first, each holding the one before it.
        vector<pair<size_t, size_t>> chain;
        for (auto &r : ranges) {
            if (!chain.empty() && (r == chain.back() || r.first > chain.back().first || r.second < chain.back().second)) continue;
            chain.push_back(r);
        }
        if (chain.empty()) chain.push_back({ offset, offset });
        for (size_t i = 0; i < chain.size(); i++) {
            j.BeginObject();
            j.Key("range");
            WriteRange(j, f.text, chain[i].first, chain[i].second);
            if (i + 1 < chain.size()) j.Key("parent");
        }
        for (size_t i = 0; i < chain.size(); i++) j.EndObject();
    }
    j.EndArray();
    return true;
}

// --- completion ---------------------------------------------------------------------

// LSP CompletionItemKind.
enum CompletionKind {
    CK_METHOD = 2, CK_FUNCTION = 3, CK_FIELD = 5, CK_VARIABLE = 6, CK_MODULE = 9, CK_PROPERTY = 10,
    CK_ENUM = 13, CK_KEYWORD = 14, CK_FOLDER = 19, CK_ENUMMEMBER = 20, CK_CONSTANT = 21, CK_STRUCT = 22,
    CK_TYPEPARAMETER = 25
};

// The items a completion offers, one per label, in groups the editor sorts
// by: what is nearest first (a local before a global before a builtin
// before a keyword).
struct Completions {
    struct Item {
        string label, detail, doc, insert, sort;
        int kind;
    };
    vector<Item> items;
    set<string> seen;

    void Add(string_view label, int kind, int group, string detail = {}, string_view doc = {},
             string_view insert = {}) {
        if (label.empty() || !seen.insert(string(label)).second) return;
        items.push_back({ string(label), std::move(detail), DocText(doc), string(insert),
                          cat(group, label), kind });
    }

    void Write(JsonOut &j) const {
        j.BeginObject();
        j.Member("isIncomplete", false);
        j.Key("items");
        j.BeginArray();
        for (auto &it : items) {
            j.BeginObject();
            j.Member("label", it.label);
            j.Member("kind", (int64_t)it.kind);
            if (!it.detail.empty()) j.Member("detail", it.detail);
            if (!it.doc.empty()) {
                j.Key("documentation");
                j.BeginObject();
                j.Member("kind", "markdown");
                j.Member("value", it.doc);
                j.EndObject();
            }
            if (!it.insert.empty() && it.insert != it.label) j.Member("insertText", it.insert);
            j.Member("sortText", it.sort);
            j.EndObject();
        }
        j.EndArray();
        j.EndObject();
    }
};

// The namespace a file's declarations are in: that of the first one the
// file declares, "" for none.
inline string_view NamespaceOfFile(const Ast &ast, int fileidx) {
    for (auto sf : ast.functions) if (sf->line.fileidx == fileidx && !sf->isnested) return sf->ns;
    for (auto st : ast.structs) if (st->line.fileidx == fileidx) return st->ns;
    for (auto en : ast.enums) if (en->line.fileidx == fileidx) return en->ns;
    for (auto al : ast.aliases) if (al->line.fileidx == fileidx) return al->ns;
    for (auto g : ast.globals) if (g->line.fileidx == fileidx) return g->ns;
    return {};
}

// The declarations of a namespace, as `leaf` or `ns::leaf` spells them
// from where the completion is.
inline void NamespaceCompletions(string_view nsname, const Namespace &ns, bool qualify, Completions &out) {
    auto name = [&](string_view leaf) { return qualify ? cat(nsname, "::", leaf) : string(leaf); };
    for (auto &[leaf, fns] : ns.functionmap)
        if (!fns.empty()) out.Add(name(leaf), CK_FUNCTION, 1, FnHeader(fns[0]), fns[0]->doc);
    for (auto &[leaf, st] : ns.structmap) out.Add(name(leaf), CK_STRUCT, 1, DeclDetail(st), st->doc);
    for (auto &[leaf, en] : ns.enummap) out.Add(name(leaf), CK_ENUM, 1, DeclDetail(en), en->doc);
    for (auto &[leaf, al] : ns.aliasmap)
        out.Add(name(leaf), CK_TYPEPARAMETER, 1, DeclDetail(al), al->doc);
    for (auto &[leaf, vd] : ns.globalmap) {
        auto def = vd->defs.empty() ? nullptr : vd->defs[0];
        out.Add(name(leaf), vd->isvar ? CK_VARIABLE : CK_CONSTANT, 1,
                cat(VarKeyword(vd), leaf, def && def->type ? cat(": ", TypeText(def->type)) : string()),
                vd->doc);
    }
}

// The names in scope at an offset: the bindings of the blocks around it
// declared before it, the enclosing functions' parameters and type
// parameters and the functions they declare, then every namespace's
// declarations (qualified where the file's is another), the builtins and
// the keywords.
inline void ScopeCompletions(const Located &loc, size_t offset, Completions &out) {
    auto &an = *loc.an;
    auto &ast = *an.ast;
    auto &f = *loc.fi;
    auto contains = [&](const Node *n) {
        auto [s, e] = NodeExtent(f, n);
        return s >= 0 && (size_t)s <= offset && offset <= (size_t)e;
    };
    auto endsbefore = [&](const Node *n) {
        auto [s, e] = NodeExtent(f, n);
        return s >= 0 && (size_t)e < offset;
    };
    auto enclosing = FunctionsAround(an, f, offset);
    function<void(Node *)> walk = [&](Node *n) {
        if (!n || !contains(n)) return;
        if (auto b = Is<Block>(n)) {
            for (auto s : b->stmts) {
                if (endsbefore(s)) {
                    if (auto vd = Is<VarDecl>(s)) {
                        if (!vd->results)
                            for (auto &name : vd->names)
                                out.Add(name, vd->isvar ? CK_VARIABLE : CK_CONSTANT, 0, cat(VarKeyword(vd), name));
                    } else if (auto fd = Is<FnDecl>(s)) {
                        out.Add(fd->sf->name, CK_FUNCTION, 0, FnHeader(fd->sf), fd->sf->doc);
                    }
                }
                walk(s);
            }
            walk(b->tail);
            return;
        }
        if (auto fl = Is<ForLoop>(n)) {
            if (contains(fl->body)) {
                out.Add(fl->var, CK_VARIABLE, 0, cat("for ", fl->var));
                if (!fl->idxvar.empty())
                    out.Add(fl->idxvar, CK_VARIABLE, 0, cat("for ", fl->var, ", ", fl->idxvar));
            }
        } else if (auto m = Is<MatchExpr>(n)) {
            // An arm's binding is in scope from the end of the arm before it
            // to the end of its own body: a body's node is anchored at its
            // operator (`circle.radius` at its `.`), not where it starts.
            auto from = NodeExtent(f, m).first;
            for (auto &arm : m->arms) {
                auto [bs, be] = NodeExtent(f, arm.body);
                if (arm.body && bs >= 0 && from >= 0 && (size_t)from <= offset && offset <= (size_t)be &&
                    !arm.pat.binder.empty())
                    out.Add(arm.pat.binder, CK_VARIABLE, 0, cat("match binding ", arm.pat.binder));
                if (be >= 0) from = be;
            }
        } else if (auto fv = Is<FunVal>(n)) {
            if (contains(fv->body)) {
                if (fv->params.empty()) out.Add("it", CK_VARIABLE, 0, "the block's parameter");
                for (auto &p : fv->params) out.Add(p.name, CK_VARIABLE, 0, cat("block parameter ", p.name));
            }
        }
        n->Children(walk);
    };
    for (auto sf : enclosing) {
        for (auto &p : sf->params)
            out.Add(p.name, CK_VARIABLE, 0, cat("parameter ", p.isvar ? "var " : "", p.name,
                                                 p.type ? cat(": ", TypeText(p.type)) : string()));
        for (auto &g : sf->generics)
            out.Add(g.name, g.integer ? CK_CONSTANT : CK_TYPEPARAMETER, 0,
                    cat(g.integer ? "integer generic parameter i64 " : "type parameter ", g.name));
        if (sf->body) walk(sf->body);
    }
    auto filens = enclosing.empty() ? NamespaceOfFile(ast, f.fileidx) : enclosing[0]->ns;
    for (auto &[nsname, ns] : ast.namespaces)
        NamespaceCompletions(nsname, ns, !nsname.empty() && nsname != filens, out);
    for (auto &b : builtindefs)
        if (!(b.flags & BF_PROPERTY))
            out.Add(b.name, CK_FUNCTION, 2, BuiltinCompletionDetail(b), BuiltinDocByKind(b.kind).doc);
    for (int t = T_IMPORT; t <= T_TF64; t++) {
        auto name = string_view(TName((TType)t));
        if (auto d = ScalarTypeDocOf(name)) out.Add(name, CK_KEYWORD, 3, "builtin type", ScalarTypeDocText(*d));
        else out.Add(name, CK_KEYWORD, 3);
    }
}

// Whether a parameter type takes a value of a type, as a call binding the
// function's type parameters would: a type parameter takes any type, a
// generic struct or enum its instantiations whose arguments its own take,
// and any other type itself; a const one only where it is const, or under a
// const reference.
inline bool TypeTakes(const TypeExpr *pt, const TypeExpr *ot, bool constref = false) {
    if (pt->kind == TY_GENERIC) return true;
    if (ot->cq && !pt->cq && !constref) return false;
    auto args = [](const vector<TypeExpr *> &ps, const vector<TypeExpr *> &os) {
        if (ps.size() != os.size()) return false;
        for (size_t i = 0; i < ps.size(); i++)
            if (!ps[i] || !os[i] || !TypeTakes(ps[i], os[i])) return false;
        return true;
    };
    if (pt->kind == TY_SLICE && (ot->kind == TY_SLICE || ot->kind == TY_ARRAY)) {
        auto osub = ot->kind == TY_SLICE ? ot->sub : ot->arr->sub;
        if (!pt->sub || !osub) return false;
        auto oconst = ot->cq || osub->cq;
        auto pconst = pt->cq || pt->sub->cq || pt->sub->kind == TY_GENERIC;
        return (!oconst || pconst) && TypeTakes(pt->sub, osub, true);
    }
    if (pt->kind == TY_ARRAY && ot->kind == TY_ARRAY) {
        if (pt->arr->akind != ot->arr->akind || !pt->arr->sub || !ot->arr->sub) return false;
        if (pt->arr->sizeexpr && pt->arr->size >= 0 && ot->arr->size >= 0 &&
            pt->arr->size != ot->arr->size)
            return false;
        return TypeTakes(pt->arr->sub, ot->arr->sub, pt->cq);
    }
    if (pt->kind == TY_REF && ot->kind == TY_REF) {
        if (!pt->ref->sub || !ot->ref->sub || (ot->ref->optional && !pt->ref->optional))
            return false;
        return TypeTakes(pt->ref->sub, ot->ref->sub, pt->cq);
    }
    if (pt->kind == TY_STRUCT && ot->kind == TY_STRUCT && !pt->struc->args.empty())
        return pt->struc->st == ot->struc->st && args(pt->struc->args, ot->struc->args);
    if (pt->kind == TY_ENUM && ot->kind == TY_ENUM && !pt->enu->args.empty())
        return pt->enu->en == ot->enu->en && args(pt->enu->args, ot->enu->args);
    auto unconst = [](string s) { return s.rfind("const ", 0) == 0 ? s.substr(6) : s; };
    return unconst(TypeText(pt)) == unconst(TypeText(ot));
}

// Whether a function's first parameter takes a value of a type, as a UFCS
// call `value.f()` passes it: untyped, or taking the value or a reference
// to it.
inline bool FirstParamTakes(const TypeExpr *pt, const TypeExpr *ot) {
    if (!pt) return true;
    if (pt->kind == TY_REF && pt->ref->sub) return TypeTakes(pt->ref->sub, ot, pt->cq);
    return TypeTakes(pt, ot);
}

// The members of the value before a `.`: the fields of its type, the
// functions that take it first (UFCS) and the builtin members of its kind;
// an enum's name offers its variants; a value whose type no instantiation
// gave offers every field and function.
inline void MemberCompletions(const Located &loc, size_t dotpos, Completions &out) {
    auto &an = *loc.an;
    auto &ast = *an.ast;
    auto &f = *loc.fi;
    auto objend = dotpos;
    while (objend > 0 && (f.text.text[objend - 1] == ' ' || f.text.text[objend - 1] == '\t' ||
                          f.text.text[objend - 1] == '\n' || f.text.text[objend - 1] == '\r'))
        objend--;
    const NodeSpan *object = nullptr;
    for (auto &s : f.spans) {
        if (s.start >= objend) break;
        if (s.end == objend && (!object || s.start >= object->start)) object = &s;
    }
    // A field's type as the instantiation has it, where there is one.
    auto fields = [&](const vector<Field> &fs, const vector<TypeExpr *> *ftypes = nullptr) {
        for (size_t i = 0; i < fs.size(); i++) {
            auto &fld = fs[i];
            if (fld.ispad || fld.hidden) continue;
            auto ft = ftypes && i < ftypes->size() && (*ftypes)[i] ? (*ftypes)[i] : fld.type;
            out.Add(fld.name, CK_FIELD, 0, cat(fld.isconst ? "let " : "", fld.name, ": ", TypeText(ft)), fld.doc);
        }
    };
    auto builtins = [&](int recv) {
        for (auto &b : builtindefs)
            if ((b.flags & (BF_MEMBER | BF_PROPERTY)) && (b.recv & recv))
                out.Add(b.name, b.flags & BF_PROPERTY ? CK_PROPERTY : CK_METHOD, 2,
                        BuiltinCompletionDetail(b), BuiltinDocByKind(b.kind).doc);
    };
    auto type = object ? an.TypeOf(object->node) : nullptr;
    if (object && !type)
        if (auto id = Is<Ident>(object->node))
            if (auto en = ast.LookupEnum(id->name, id->ns)) {
                for (auto &v : en->variants) out.Add(v.name, CK_ENUMMEMBER, 0, VariantHeader(en, &v), v.doc);
                return;
            }
    if (!type) {
        for (auto st : ast.structs) fields(st->fields);
        for (auto en : ast.enums) for (auto &v : en->variants) fields(v.fields);
        for (auto sf : an.sourcefunctions)
            if (!sf->isnested && !sf->params.empty()) out.Add(sf->name, CK_METHOD, 1, FnHeader(sf), sf->doc);
        builtins(BR_ANY);
        return;
    }
    type = DerefType(type);
    if (type->kind == TY_STRUCT) {
        auto inst = type->struc->inst;
        fields(type->struc->st->fields, inst && !inst->failed ? &inst->ftypes : nullptr);
    } else if (type->kind == TY_VARIANT && type->var->variant) {
        auto adt = AdtOf(type);
        auto inst = adt ? adt->enu->inst : nullptr;
        const vector<TypeExpr *> *ftypes = nullptr;
        if (inst && !inst->failed) {
            auto vi = (size_t)(type->var->variant - inst->en->variants.data());
            if (vi < inst->vftypes.size()) ftypes = &inst->vftypes[vi];
        }
        fields(type->var->variant->fields, ftypes);
    }
    auto usermethods = [&] {
        // The functions a UFCS call can name from here (Ast::LookupMethods):
        // those of the type's namespace, the call's and the global one.
        auto enclosing = FunctionsAround(an, f, dotpos);
        auto usens = enclosing.empty() ? NamespaceOfFile(ast, f.fileidx) : enclosing[0]->ns;
        auto tns = NominalNs(type);
        for (auto sf : an.sourcefunctions)
            if (!sf->isnested && !sf->params.empty() && (sf->ns.empty() || sf->ns == usens || sf->ns == tns) &&
                FirstParamTakes(sf->params[0].type, type))
                out.Add(sf->name, CK_METHOD, 1, FnHeader(sf), sf->doc);
    };
    // The checker resolves array member calls to the builtin first (§7.1),
    // but tries user methods before builtins on any other receiver; first
    // insert wins a shared label.
    if (type->kind == TY_ARRAY) {
        builtins(RecvKindOf(type));
        usermethods();
    } else {
        usermethods();
        builtins(RecvKindOf(type));
    }
}

// On an `import` line, the modules and directories of the one directory the
// components before the cursor name, in each place ParseProgram looks, in
// its order: the importing file's package and relative directory, the
// packages the root declared, the blessed packages by name, and the standard
// library. A buffer not on disk counts as a module too. No directory is
// walked deeper than that one. False where the text is not an import name,
// a function's body or a comment included.
inline bool ImportCompletions(Workspace &ws, const Located &loc, size_t start, Completions &out) {
    auto &ast = *loc.an->ast;
    auto &text = loc.fi->text.text;
    auto line = string_view(text).substr(0, start);
    line.remove_prefix(line.rfind('\n') + 1);
    auto skipblanks = [&] { while (!line.empty() && (line[0] == ' ' || line[0] == '\t')) line.remove_prefix(1); };
    skipblanks();
    if (line.size() < 7 || line.substr(0, 6) != "import" || IsIdentCont(line[6]) ||
        !FunctionsAround(*loc.an, *loc.fi, start).empty())
        return false;
    line.remove_prefix(6);
    skipblanks();
    auto relative = !line.empty() && line[0] == '.';
    if (relative) line.remove_prefix(1);
    string sub;   // The components before this one, each with its slash.
    for (auto c : line) {
        if (c != '.' && !IsIdentCont(c)) return false;
        sub += c == '.' ? '/' : c;
    }
    auto &self = ast.sources[(size_t)loc.fi->fileidx].first;
    auto selfkey = PathKey(self);
    auto list = [&](const string &dir, const string &detail) {
        auto add = [&](const string &path, const string &name, int kind) {
            if (name.empty() || !IsIdentStart(name[0]) || LookupKeyword(name) != T_IDENT ||
                !all_of(name.begin(), name.end(), [](char c) { return IsIdentCont(c); }))
                return;
            if (PathKey(path) == selfkey) out.seen.insert(name);
            else out.Add(name, kind, 0, detail);
        };
        std::error_code ec;
        for (filesystem::directory_iterator it(filesystem::path(dir), ec), end;
             !ec && it != end; it.increment(ec)) {
            auto &p = it->path();
            std::error_code fec;
            auto isdir = it->is_directory(fec);
            if (fec) continue;
            if (isdir) add(p.string(), p.filename().string(), CK_FOLDER);
            else if (p.extension() == ".goose") add(p.string(), p.stem().string(), CK_MODULE);
        }
        for (auto &[key, doc] : ws.open) {
            if (PathKey(DirOf(doc.path)) != PathKey(dir) ||
                filesystem::path(doc.path).extension() != ".goose")
                continue;
            add(doc.path, PathStem(doc.path), CK_MODULE);
        }
    };
    if (relative) {
        list(cat(DirOf(self), sub), "relative module");
        return true;
    }
    auto pkg = (size_t)ast.filepkg[(size_t)loc.fi->fileidx];
    list(cat(ast.packages[pkg].root, sub), "module");
    for (size_t i = 1; i < ast.packages.size(); i++) {
        auto &p = ast.packages[i];
        if (i == pkg || p.stdlib) continue;
        if (sub.empty()) out.Add(p.name, CK_MODULE, 0, "package");
        else if (sub.rfind(p.name + "/", 0) == 0)
            list(cat(p.root, sub.substr(p.name.size() + 1)), cat("package ", p.name));
    }
    if (sub.empty())
        for (auto &b : BlessedTable()) out.Add(b.import, CK_MODULE, 0, cat("package ", b.package));
    for (auto &dir : ws.stdlibdirs) list(cat(dir, sub), "standard library");
    return true;
}

inline bool Completion(Workspace &ws, const Json &params, JsonOut &j) {
    Located loc;
    if (!Locate(ws, params, loc)) return false;
    auto &text = loc.fi->text.text;
    auto offset = min(loc.offset, text.size());
    // The name being typed, and what comes before it: a `.`, a `::`, or
    // anything else.
    auto start = offset;
    while (start > 0 && IsIdentCont(text[start - 1])) start--;
    Completions out;
    if (ImportCompletions(ws, loc, start, out)) {
    } else if (start > 0 && text[start - 1] == '.' && !(start > 1 && text[start - 2] == '.')) {
        MemberCompletions(loc, start - 1, out);
    } else if (start > 1 && text[start - 1] == ':' && text[start - 2] == ':') {
        auto nsend = start - 2;
        auto nsstart = nsend;
        while (nsstart > 0 && IsIdentCont(text[nsstart - 1])) nsstart--;
        auto nsname = loc.an->ast->ResolveNsAlias(loc.fi->fileidx, text.substr(nsstart, nsend - nsstart));
        if (auto ns = loc.an->ast->FindNS(nsname)) NamespaceCompletions(nsname, *ns, false, out);
    } else {
        ScopeCompletions(loc, offset, out);
    }
    out.Write(j);
    return true;
}

// --- code lens --------------------------------------------------------------------------

// Above each top-level generic function, how many specializations it has,
// their lines as the lens's data; above `main`, "Run". A lens names a
// command only where the client said it has one (Workspace::clientcommands):
// the count is a title alone otherwise, and there is no "Run".
inline bool CodeLenses(Workspace &ws, const Json &params, JsonOut &j) {
    Located loc;
    if (!Locate(ws, params, loc, false)) return false;
    auto &an = *loc.an;
    auto &f = *loc.fi;
    auto lens = [&](const Place &p, const string &title, const char *command,
                    const function<void()> &arguments, const function<void()> &data) {
        j.BeginObject();
        j.Key("range");
        WriteRange(j, f.text, p.start, p.start + p.len);
        j.Key("command");
        j.BeginObject();
        j.Member("title", title);
        j.Member("command", command);
        if (arguments) {
            j.Key("arguments");
            j.BeginArray();
            arguments();
            j.EndArray();
        }
        j.EndObject();
        if (data) {
            j.Key("data");
            data();
        }
        j.EndObject();
    };
    j.BeginArray();
    for (auto d : an.ast->topdecls) {
        auto fd = Is<FnDecl>(d);
        if (!fd || d->line.fileidx != f.fileidx) continue;
        auto sf = fd->sf;
        auto p = PlaceOfFn(an, sf);
        if (!p.Known() || p.fileidx != f.fileidx) continue;
        if (sf->IsGeneric()) {
            auto lines = SpecLines(sf);
            auto title = lines.empty() ? string("not instantiated")
                                       : cat(lines.size(), lines.size() == 1 ? " instantiation" : " instantiations");
            auto writelines = [&] {
                j.BeginArray();
                for (auto &l : lines) j.Str(l);
                j.EndArray();
            };
            if (!lines.empty() && ws.clientcommands.count("goose.showInstantiations"))
                lens(p, title, "goose.showInstantiations", [&] {
                    j.Str(sf->qname);
                    writelines();
                }, writelines);
            else
                lens(p, title, "", {}, writelines);
        }
        if (sf->qname == "main" && ws.clientcommands.count("goose.run"))
            lens(p, "Run", "goose.run", [&] { j.Str(f.uri); }, {});
    }
    j.EndArray();
    return true;
}

// --- formatting --------------------------------------------------------------

// The lines of a text, each with its line break (the last may have none).
inline vector<string_view> LinesOf(string_view text) {
    vector<string_view> lines;
    for (size_t at = 0; at < text.size();) {
        auto nl = text.find('\n', at);
        auto end = nl == string_view::npos ? text.size() : nl + 1;
        lines.push_back(text.substr(at, end - at));
        at = end;
    }
    return lines;
}

// A line less its line break, `\r\n` or `\n`: lines that differ only there
// are the same line.
inline string_view LineBody(string_view l) {
    if (!l.empty() && l.back() == '\n') l.remove_suffix(1);
    if (!l.empty() && l.back() == '\r') l.remove_suffix(1);
    return l;
}

// The changes to the lines [lo, hi). Layout records the source lines of
// its output so that repeated identical statements stay paired with their
// own lines. The indentation of a multi-line string, including its closing
// delimiter, must change as a unit or its value can change.
inline vector<TextChange> RangeChanges(string_view text, string_view formatted,
                                       const vector<pair<size_t, size_t>> &spans, size_t lo, size_t hi) {
    vector<TextChange> out;
    auto from = LinesOf(text), to = LinesOf(formatted);
    size_t i = 0, j = 0, off = 0;
    auto dropblank = [&](size_t end) {
        while (i < min(end, lo)) off += from[i++].size();
        auto start = off;
        while (i < min(end, hi)) off += from[i++].size();
        if (off > start) out.push_back({ start, off, "" });
    };
    for (auto [first, last] : spans) {
        dropblank(first);
        if (i >= hi) return out;
        auto within = first >= lo && last <= hi;
        for (; i < last; i++, j++) {
            auto end = off + from[i].size();
            if (within && LineBody(from[i]) != LineBody(to[j]))
                out.push_back({ off, end, string(to[j]) });
            off = end;
        }
    }
    if (i < hi) dropblank(from.size());
    return out;
}

// `textDocument/formatting`: the open document's text as `goose format`
// writes it, as the changes to its lines (LineChanges), none where it is
// formatted. The editor's text is formatted, not the analysis's, so no
// analysis is waited for. 0 for null: a document not open, or one that does
// not parse, whose errors the diagnostics show already; 1 for the edits in
// `j`; 2 for a result that failed the formatter's check, `error` saying why.
//
// `textDocument/rangeFormatting` and `textDocument/onTypeFormatting` are the
// same, less the changes to lines outside the range (`params.range`, or for
// a keystroke the line of `params.position`): the whole document is
// formatted, since the formatter needs its tokens from the start, and only
// the edits within the range are given (RangeChanges).
inline int FormatDocument(Workspace &ws, const Json &params, JsonOut &j, string &error, bool ranged = false) {
    auto td = params.Get("textDocument");
    auto uri = JsonStr(td ? td->Get("uri") : nullptr);
    auto it = ws.open.find(PathKey(PathOfUri(uri)));
    if (uri.empty() || it == ws.open.end()) return 0;
    auto &text = it->second.text;
    vector<pair<size_t, size_t>> spans;
    auto res = Format(text, it->second.path, false, ranged ? &spans : nullptr);
    if (!res.ok) {
        if (res.internal.empty()) return 0;
        error = cat("internal error formatting ", it->second.path, ": ", res.internal);
        return 2;
    }
    TextIndex t;
    t.Index(text);
    // A byte-order mark the editor kept in the text is no line's.
    auto bom = text.compare(0, 3, "\xEF\xBB\xBF") == 0 ? (size_t)3 : 0;
    auto source = string_view(text).substr(bom);
    vector<TextChange> changes;
    if (!ranged) {
        changes = LineChanges(source, res.text);
    } else {
        // The lines [first, last] the range touches, clamped to the
        // document (positions are uintegers a client may send at their
        // largest); a range ending at the start of a line does not touch
        // that line, and one wholly before or after the text touches none.
        int64_t first, last;
        if (auto range = params.Get("range")) {
            auto s = range->Get("start"), e = range->Get("end");
            if (!s || !e) return 0;
            first = JsonInt(s->Get("line"));
            last = JsonInt(e->Get("line"));
            if (last > first && JsonInt(e->Get("character")) == 0) last--;
        } else if (auto pos = params.Get("position")) {
            first = last = JsonInt(pos->Get("line"));
        } else {
            return 0;
        }
        auto nlines = (int64_t)t.Lines();
        first = max<int64_t>(first, 0);
        last = min<int64_t>(last, nlines - 1);
        if (first <= last)
            changes = RangeChanges(source, res.text, spans, (size_t)first, (size_t)last + 1);
    }
    j.BeginArray();
    auto place = [&](const char *key, size_t offset) {
        auto [line, character] = t.PositionOf(offset);
        j.Key(key);
        j.BeginObject();
        j.Member("line", (int64_t)line);
        j.Member("character", (int64_t)character);
        j.EndObject();
    };
    // The formatter's line breaks are `\n`; a document whose lines end in
    // `\r\n` keeps them, rather than having the lines that changed end in
    // `\n` and the others in `\r\n`.
    auto firstnl = text.find('\n');
    auto crlf = firstnl != string::npos && firstnl > 0 && text[firstnl - 1] == '\r';
    for (auto &c : changes) {
        j.BeginObject();
        j.Key("range");
        j.BeginObject();
        place("start", c.start ? c.start + bom : 0);
        place("end", c.end + bom);
        j.EndObject();
        if (crlf) {
            string nt;
            for (auto ch : c.text) {
                if (ch == '\n') nt += '\r';
                nt += ch;
            }
            j.Member("newText", nt);
        } else {
            j.Member("newText", c.text);
        }
        j.EndObject();
    }
    j.EndArray();
    return 1;
}

}  // namespace goose
