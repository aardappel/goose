// Goose compiler — the language server's editing features (docs/design/
// language_server.md §6): prepare rename, document highlights, go to type
// definition, and code actions (quick fixes for a redundant `&`, immutable
// `let` bindings, by-value `for`/`match` binders, and unknown names, plus
// the fix-all action). Each takes the request's params and writes its
// result, or writes nothing and returns false for a null result; what they
// find names with is lsp_features.h's.
#pragma once

namespace goose {
// `textDocument/prepareRename`: the range of the name's leaf at the
// position (`ns::name` renames `name`), with the leaf as the placeholder,
// or false with the reason it cannot be renamed.
inline bool PrepareRename(Workspace &ws, const Json &params, JsonOut &j, string &error) {
    Located loc;
    if (!Locate(ws, params, loc)) {
        error = "the file has not been analyzed yet";
        return false;
    }
    const Occurrence *occ;
    Place target;
    if (!RenameTarget(loc, occ, target, error)) return false;
    auto leaf = LeafOf(occ->name);
    auto start = occ->start + (occ->name.size() - leaf.size());
    j.BeginObject();
    j.Key("range");
    WriteRange(j, loc.fi->text, start, occ->start + occ->len);
    j.Member("placeholder", leaf);
    j.EndObject();
    return true;
}

// Whether the occurrence of a name at [start, end) is assigned there: an
// `=` (not `==` or `=>`), a compound assignment (`+=`, `<<=`...) or an
// `++`/`--` after it, or an `++`/`--` before it. From the text: a field or
// element assigned through the name (`x.f = 1`, `x[i] = 1`) is a read of
// the name.
inline bool AssignedAt(string_view text, size_t start, size_t end) {
    auto i = end;
    while (i < text.size() && (text[i] == ' ' || text[i] == '\t')) i++;
    auto rest = text.substr(i);
    if (rest.substr(0, 2) == "++" || rest.substr(0, 2) == "--") return true;
    if (!rest.empty() && rest[0] == '=') return rest.size() < 2 || (rest[1] != '=' && rest[1] != '>');
    for (auto op : { "+=", "-=", "*=", "/=", "%=", "&=", "|=", "^=", "<<=", ">>=" })
        if (rest.substr(0, strlen(op)) == op) return true;
    auto j = start;
    while (j > 0 && (text[j - 1] == ' ' || text[j - 1] == '\t')) j--;
    return j >= 2 && (text.substr(j - 2, 2) == "++" || text.substr(j - 2, 2) == "--");
}

// `textDocument/documentHighlight`: every occurrence in the document of
// what the name at the position declares or uses, as references finds them
// but in this file of this analysis only: the declaration, a field's
// initializer in a struct literal and an assignment as writes, the other
// uses as reads. Empty where the name resolves to nothing.
inline bool DocumentHighlights(Workspace &ws, const Json &params, JsonOut &j) {
    Located loc;
    if (!Locate(ws, params, loc)) return false;
    auto occ = OccurrenceAt(loc);
    j.BeginArray();
    if (occ) {
        auto target = DefinitionOf(loc, *occ);
        if (target.Known()) {
            auto leaf = LeafOf(occ->name);
            for (auto &o : loc.fi->occs) {
                if (LeafOf(o.name) != leaf) continue;
                auto p = DefinitionOf(loc, o);
                if (!p.Known() || p.fileidx != target.fileidx || p.start != target.start) continue;
                j.BeginObject();
                j.Key("range");
                WriteRange(j, loc.fi->text, o.start, o.start + o.len);
                auto write = o.IsDeclaration() || o.kind == Occurrence::INIT ||
                             AssignedAt(loc.fi->text.text, o.start, o.start + o.len);
                j.Member("kind", (int64_t)(write ? 3 : 2));   // Write, Read.
                j.EndObject();
            }
        }
    }
    j.EndArray();
    return true;
}

// --- go to type definition ----------------------------------------------------------

// The type of the value an occurrence names or declares, as the first
// specialization that checked it gave it; null for none.
inline TypeExpr *ValueTypeOf(const Located &loc, const Occurrence &occ) {
    auto &an = *loc.an;
    switch (occ.kind) {
        case Occurrence::TYPE:  return occ.type;
        case Occurrence::FIELD: return occ.field->type;
        case Occurrence::INIT: {
            auto f = FieldOfInit(an, occ);
            return f ? f->type : nullptr;
        }
        case Occurrence::STORAGE: {
            auto g = StorageNamed(occ);
            return g ? g->type : nullptr;
        }
        case Occurrence::FN:    return occ.sf->rets.empty() ? nullptr : occ.sf->rets[0];
        case Occurrence::PARAM: {
            if (occ.param->type) return occ.param->type;
            auto idx = (size_t)(occ.param - occ.sf->params.data());
            for (auto sp : occ.sf->specs)
                if (!sp->isfunval && idx < sp->argtypes.size()) return sp->argtypes[idx];
            return nullptr;
        }
        case Occurrence::GLOBAL: case Occurrence::LOCAL: {
            auto i = (size_t)occ.index;
            auto c = an.Find(occ.node, [i](const Node *n) {
                auto x = Is<VarDecl>(n);
                return x && x->defs.size() > i && x->defs[i] && x->defs[i]->type;
            });
            if (c) return Is<VarDecl>(c)->defs[i]->type;
            return Is<VarDecl>(occ.node)->type;
        }
        case Occurrence::BINDER: {
            if (Is<ForLoop>(occ.node)) {
                auto c = an.Find(occ.node, [&](const Node *n) {
                    auto x = Is<ForLoop>(n);
                    return x && (occ.index ? x->idxdef : x->vdef);
                });
                if (c) return occ.index ? Is<ForLoop>(c)->idxdef->type : Is<ForLoop>(c)->vdef->type;
            } else if (Is<MatchExpr>(occ.node)) {
                auto c = an.Find(occ.node, [&](const Node *n) {
                    auto x = Is<MatchExpr>(n);
                    return x && (size_t)occ.index < x->arms.size() && x->arms[(size_t)occ.index].binder;
                });
                if (c) return Is<MatchExpr>(c)->arms[(size_t)occ.index].binder->type;
            } else if (auto fv = Is<FunVal>(occ.node)) {
                if (auto it = an.fvbinders.find(fv); it != an.fvbinders.end())
                    for (auto &fb : it->second)
                        if (fb.idx == occ.index && fb.vd->type) return fb.vd->type;
            }
            for (auto &[vd, p] : an.defplaces)
                if (p.fileidx == loc.fi->fileidx && p.start == occ.start && vd->type) return vd->type;
            return nullptr;
        }
        case Occurrence::IDENT: case Occurrence::DOT:
            // A callee: the type of the call's value, what the function returns.
            if (occ.callee && occ.call)
                if (auto t = an.TypeOf(occ.call)) return t;
            if (occ.kind == Occurrence::IDENT)
                if (auto ci = ResolvedIdent(an, occ); ci && ci->vdef) return ci->vdef->type;
            if (auto g = ConstantNamed(an, occ.node)) return g->type;
            return an.TypeOf(occ.node);
        default:
            return nullptr;
    }
}

// The declaration of the type a value has, looking through references,
// optionals, slices and arrays to what they hold: a struct, an enum, a
// variant, an alias as written, or a type parameter in scope at `offset`.
inline Place PlaceOfType(const Located &loc, TypeExpr *t, size_t offset) {
    auto &an = *loc.an;
    for (int depth = 0; t && depth < 32; depth++) {
        if (t->aliasuse) return PlaceOfName(an, t->aliasuse->line.fileidx, t->aliasuse->name, t->aliasuse->line);
        switch (t->kind) {
            case TY_REF:    t = t->ref->sub; continue;
            case TY_SLICE:  t = t->sub; continue;
            case TY_ARRAY:  t = t->arr->sub; continue;
            case TY_STRUCT:
                if (t->struc->st->unknown) return {};
                return PlaceOfName(an, t->struc->st->line.fileidx, t->struc->st->name, t->struc->st->line);
            case TY_ENUM:   return PlaceOfName(an, t->enu->en->line.fileidx, t->enu->en->name, t->enu->en->line);
            case TY_VARIANT:
                return t->var->variant ? PlaceOfLine(an, t->var->variant->line, t->var->variant->name.size()) : Place {};
            case TY_GENERIC:
                if (auto g = GenericAt(an, loc.fi->fileidx, offset, t->named->name))
                    return PlaceOfLine(an, g->line, g->name.size());
                return {};
            default:        return {};
        }
    }
    return {};
}

// `textDocument/typeDefinition`: from a value (a variable, parameter,
// field, member, call or function) to the declaration of its type; from a
// type's own name or declaration, that declaration.
inline bool TypeDefinition(Workspace &ws, const Json &params, JsonOut &j) {
    Located loc;
    if (!Locate(ws, params, loc)) return false;
    auto occ = OccurrenceAt(loc);
    if (!occ) return false;
    Place p;
    switch (occ->kind) {
        case Occurrence::STRUCT: case Occurrence::ENUM: case Occurrence::ALIAS:
        case Occurrence::VARIANT: case Occurrence::GENERIC:
            p = DefinitionOf(loc, *occ);
            break;
        default:
            // A name of a type used as a value (`Shape.Square`'s `Shape`).
            if (occ->kind == Occurrence::IDENT && !occ->callee && !ResolvedIdent(*loc.an, *occ)) {
                auto id = Is<Ident>(occ->node);
                if (loc.an->ast->LookupEnum(id->name, id->ns) || loc.an->ast->LookupStruct(id->name, id->ns)) {
                    p = DefinitionOf(loc, *occ);
                    break;
                }
            }
            p = PlaceOfType(loc, ValueTypeOf(loc, *occ), occ->start);
            break;
    }
    if (!p.Known()) return false;
    WritePlace(j, *loc.an, p);
    return true;
}

// --- code actions ----------------------------------------------------------------------

// The edit distance between two names (insertions, deletions, substitutions
// and swaps of neighbours), or `most + 1` once it is sure to exceed `most`.
inline size_t NameDistance(string_view a, string_view b, size_t most) {
    if ((a.size() > b.size() ? a.size() - b.size() : b.size() - a.size()) > most) return most + 1;
    vector<size_t> prev2(b.size() + 1), prev(b.size() + 1), cur(b.size() + 1);
    for (size_t j = 0; j <= b.size(); j++) prev[j] = j;
    for (size_t i = 1; i <= a.size(); i++) {
        cur[0] = i;
        auto best = cur[0];
        for (size_t j = 1; j <= b.size(); j++) {
            auto ca = (char)tolower((unsigned char)a[i - 1]), cb = (char)tolower((unsigned char)b[j - 1]);
            cur[j] = min({ prev[j] + 1, cur[j - 1] + 1, prev[j - 1] + (ca == cb ? 0 : 1) });
            if (i > 1 && j > 1 && a[i - 1] == b[j - 2] && a[i - 2] == b[j - 1])
                cur[j] = min(cur[j], prev2[j - 2] + 1);
            best = min(best, cur[j]);
        }
        if (best > most) return most + 1;
        swap(prev2, prev);
        swap(prev, cur);
    }
    return prev[b.size()];
}

// The names among `candidates` close enough to `name` to be what was meant,
// nearest first, at most three.
inline vector<string> NearNames(string_view name, const set<string> &candidates) {
    auto most = name.size() <= 3 ? (size_t)1 : name.size() <= 6 ? (size_t)2 : (size_t)3;
    vector<pair<size_t, string>> found;
    for (auto &c : candidates) {
        if (c == name || c.empty()) continue;
        auto d = NameDistance(name, c, most);
        if (d <= most) found.push_back({ d, c });
    }
    sort(found.begin(), found.end());
    vector<string> out;
    for (auto &[d, c] : found) {
        if (out.size() == 3) break;
        out.push_back(c);
    }
    return out;
}

// What a diagnostic's message says is unknown, and what kind of name it
// is: a value or function ("unknown identifier: x", "unknown function: f",
// "unknown variable: x"), a member ("unknown function or member: m"), a type
// ("unknown type: T"), a field ("struct S has no field f", "S has no field
// f" of a struct literal, "variant E.V has no field f") or a variant ("enum
// E has no variant named V").
struct UnknownName {
    enum Kind { NONE, VALUE, FUNCTION, MEMBER, TYPE, FIELD, VARIANT } kind = NONE;
    string name;
    string owner;   // FIELD: the struct, or `E.V` for a variant's; VARIANT: the enum.
};

inline UnknownName UnknownNameIn(string_view message) {
    UnknownName u;
    auto take = [&](string_view prefix, UnknownName::Kind kind) {
        if (message.substr(0, prefix.size()) != prefix) return false;
        auto rest = message.substr(prefix.size());
        size_t n = 0;
        while (n < rest.size() && (IsIdentCont(rest[n]) || rest[n] == ':')) n++;
        if (!n) return false;
        u.kind = kind;
        u.name = string(rest.substr(0, n));
        return true;
    };
    if (take("unknown identifier: ", UnknownName::VALUE) || take("unknown variable: ", UnknownName::VALUE) ||
        take("unknown function or member: ", UnknownName::MEMBER) ||
        take("unknown function: ", UnknownName::FUNCTION) || take("unknown type: ", UnknownName::TYPE))
        return u;
    // The owner: the word before ` has no ...` (after `struct `, `variant `,
    // `enum ` or nothing), less a generic's arguments.
    auto owner = [&](size_t at) {
        auto o = message.substr(0, at);
        auto sp = o.find_last_of(' ');
        if (sp != string_view::npos) o.remove_prefix(sp + 1);
        auto gs = o.find('<');
        return string(o.substr(0, gs));
    };
    if (auto at = message.find(" has no field "); at != string_view::npos && message.substr(0, 3) != "in ") {
        u.owner = owner(at);
        if (take(message.substr(0, at + 14), UnknownName::FIELD)) return u;
    }
    if (auto at = message.find(" has no variant named "); at != string_view::npos && message.substr(0, 5) == "enum ") {
        u.owner = owner(at);
        if (take(message.substr(0, at + 22), UnknownName::VARIANT)) return u;
    }
    return {};
}

// The names that could stand where an unknown one is: those of its kind the
// program declares, the builtins and the primitive types.
inline set<string> NamesLike(const Located &loc, const UnknownName &u, size_t offset) {
    auto &an = *loc.an;
    auto &ast = *an.ast;
    set<string> names;
    auto add = [&](string_view n) { if (IsIdentifier(LeafOf(n))) names.insert(string(n)); };
    switch (u.kind) {
        case UnknownName::FIELD:
            if (auto dot = u.owner.find('.'); dot != string::npos) {
                // A variant's payload fields.
                for (auto en : ast.enums)
                    if (en->qname == u.owner.substr(0, dot) || en->name == u.owner.substr(0, dot))
                        if (auto v = en->FindVariant(u.owner.substr(dot + 1)))
                            for (auto &f : v->fields) if (!f.ispad) add(f.name);
            } else {
                for (auto st : ast.structs)
                    if (st->qname == u.owner || st->name == u.owner)
                        for (auto &f : st->fields) if (!f.ispad) add(f.name);
            }
            break;
        case UnknownName::VARIANT:
            for (auto en : ast.enums)
                if (en->qname == u.owner || en->name == u.owner)
                    for (auto &v : en->variants) add(v.name);
            break;
        case UnknownName::TYPE:
            for (auto st : ast.structs) if (!st->unknown) add(st->qname);
            for (auto en : ast.enums) add(en->qname);
            for (auto al : ast.aliases) add(al->qname);
            for (auto p : { "i8", "i16", "i32", "i64", "u8", "u16", "u32", "u64", "f32", "f64", "bool" }) add(p);
            // The type parameters in scope where it is: a generic struct's,
            // enum's or function's.
            for (auto st : ast.structs)
                for (auto &g : st->generics)
                    if (GenericAt(an, loc.fi->fileidx, offset, g.name)) add(g.name);
            for (auto en : ast.enums)
                for (auto &g : en->generics)
                    if (GenericAt(an, loc.fi->fileidx, offset, g.name)) add(g.name);
            for (auto sf : ast.functions)
                for (auto &g : sf->generics)
                    if (GenericAt(an, loc.fi->fileidx, offset, g.name)) add(g.name);
            break;
        case UnknownName::MEMBER:
            // Any function (a call through UFCS) or builtin, member or not.
            for (auto sf : ast.functions) add(sf->qname);
            for (auto &b : builtindefs) add(b.name);
            break;
        default: {
            // A value or a function: the names in scope where it is, as
            // completion offers them there (the bindings of the blocks
            // around it declared before it, the enclosing functions'
            // parameters, the program's declarations, the builtins), less
            // the keywords.
            Completions scope;
            ScopeCompletions(loc, offset, scope);
            for (auto &it : scope.items) {
                if (it.kind == CK_KEYWORD) continue;
                // A call's callee is a function: not a variable, and not a
                // builtin property (`len`), which takes no call.
                if (u.kind == UnknownName::FUNCTION) {
                    if (it.kind != CK_FUNCTION) continue;
                    auto b = LookupBuiltin(it.label);
                    if (b && (b->flags & BF_PROPERTY)) continue;
                }
                add(it.label);
            }
            break;
        }
    }
    return names;
}

// Where in the text a diagnostic at [start, end) spells `name`: the first
// whole word that is it from the diagnostic's start to the end of its last
// line, else the last before the start on its first line; after a `.` for
// a member or a field read through one; npos for nowhere.
inline size_t SpellingOf(string_view text, size_t start, size_t end, string_view name, bool member) {
    // The diagnostic's lines, from the start of its first: the compiler
    // may point after the name (a struct literal's field, at its value).
    auto from = start;
    while (from > 0 && text[from - 1] != '\n') from--;
    auto stop = text.find('\n', max(start, end));
    if (stop == string_view::npos) stop = text.size();
    auto before = string_view::npos;
    for (auto at = text.find(name, from); at != string_view::npos && at + name.size() <= stop;
         at = text.find(name, at + 1)) {
        if (at > 0 && (IsIdentCont(text[at - 1]) || (text[at - 1] == ':' && name.find(':') == string_view::npos)))
            continue;
        if (at + name.size() < text.size() && IsIdentCont(text[at + name.size()])) continue;
        if (member) {
            auto b = at;
            while (b > 0 && (text[b - 1] == ' ' || text[b - 1] == '\t')) b--;
            if (b == 0 || text[b - 1] != '.') continue;
        }
        if (at >= start) return at;   // The first from the diagnostic on,
        before = at;                  // else the last before it.
    }
    return before;
}

// The `&` a "redundant &" warning at `start` is about: the first one from
// there on its line; npos for none.
inline size_t RedundantAmpersandAt(string_view text, size_t start) {
    for (auto at = start; at < text.size() && text[at] != '\n'; at++)
        if (text[at] == '&') return at;
    return string_view::npos;
}

inline bool IsRedundantRef(string_view message) { return message.substr(0, 12) == "redundant &:"; }

// The edit Diagnostic::fix stands for: `len` bytes at a place replaced by
// `text`. At no known place where the declaration is not one to change: a
// parameter's, a `const` one, a field's, or one of a library.
struct DeclarationEdit { Place at; size_t len = 0; string text, title; };

inline DeclarationEdit EditOfFix(const Analysis &an, const Diagnostic::Fix &fix) {
    Place at;
    for (size_t i = 0; i < an.files.size() && !at.Known(); i++) at = an.PlaceOfView((int)i, fix.name);
    if (!at.Known() || an.ast->StdlibFile(at.fileidx) || an.ast->FetchedOrBuiltinFile(at.fileidx)) return {};
    if (fix.byref)
        return { at, 0, "&", cat("Bind `", fix.name, "` by reference (`&", fix.name, "`)") };
    auto &file = an.files[(size_t)at.fileidx];
    auto decl = file.At(at.start);
    auto vd = decl ? Is<VarDecl>(decl->node) : nullptr;
    if (!vd || vd->isvar || vd->isconst || vd->names.empty()) return {};
    auto start = file.text.OffsetOf(vd->line.line, vd->line.col);
    auto end = an.OffsetOfView(at.fileidx, vd->names[0]);
    if (start < 0 || end < start) return {};
    // The declaration may start with reusable[] and comments can contain "let".
    string_view text = file.text.text;
    for (auto i = (size_t)start; i + 3 <= (size_t)end;) {
        if (text.substr(i, 3) == "let") {
            at.start = i;
            return { at, 3, "var", "Change `let` to `var`" };
        }
        i = max(i + 1, SkipCommentOrLiteral(text, i));
    }
    return {};
}

// One text edit, as the protocol has it.
inline void WriteTextEdit(JsonOut &j, const TextIndex &t, size_t start, size_t end, string_view text) {
    j.BeginObject();
    j.Key("range");
    WriteRange(j, t, start, end);
    j.Member("newText", text);
    j.EndObject();
}

// A value the client sent, written back as it came: a diagnostic a code
// action names.
inline void WriteJson(JsonOut &j, const Json &v) {
    switch (v.kind) {
        case Json::NUL:    j.Null(); break;
        case Json::BOOL:   j.Bool(v.b); break;
        case Json::NUMBER:
            if (v.num >= -9.2e18 && v.num <= 9.2e18 && v.num == (double)(int64_t)v.num) j.Int((int64_t)v.num);
            else { char buf[32]; snprintf(buf, sizeof buf, "%.17g", v.num); j.Raw(buf); }
            break;
        case Json::STRING: j.Str(v.str); break;
        case Json::ARRAY:
            j.BeginArray();
            for (auto &e : v.arr) WriteJson(j, e);
            j.EndArray();
            break;
        case Json::OBJECT:
            j.BeginObject();
            for (auto &[k, e] : v.obj) { j.Key(k); WriteJson(j, e); }
            j.EndObject();
            break;
    }
}

// `textDocument/codeAction`: the quick fixes for the diagnostics the client
// sends in the request's context, on the analyzed text of the document:
//   - "redundant &: ..." warnings: remove the `&`;
//   - a diagnostic whose checker-recorded `Diagnostic::fix` names a `let`
//     declaration or by-value `for`/`match` binder (outside library files):
//     replace `let` with `var`, or insert `&` before the binder;
//   - an unknown name, function, member, type or field: each declared or
//     builtin name of its kind within a few edits of it, nearest first;
// and with `only` asking for `source` or `source.fixAll` (or not asking),
// one action removing every redundant `&` the analysis warns of in the
// document.
inline bool CodeActions(Workspace &ws, const Json &params, JsonOut &j) {
    Located loc;
    if (!Locate(ws, params, loc, false)) return false;
    auto &an = *loc.an;
    auto &t = loc.fi->text;
    auto text = t.text;
    auto context = params.Get("context");
    auto diags = context ? context->Get("diagnostics") : nullptr;
    auto only = context ? context->Get("only") : nullptr;
    auto wants = [&](string_view kind) {
        if (!only || only->kind != Json::ARRAY) return true;
        for (auto &k : only->arr)
            if (k.kind == Json::STRING && (kind == k.str || kind.substr(0, k.str.size() + 1) == k.str + "."))
                return true;
        return false;
    };
    auto offsetOf = [&](const Json *pos) {
        return pos ? t.OffsetOfPosition(JsonInt(pos->Get("line")), JsonInt(pos->Get("character"))) : (size_t)0;
    };
    // An action with edits in the file `f`, for the diagnostic `d`.
    auto actionin = [&](const FileIndex &f, const string &title, const char *kind, const Json *d,
                        bool preferred, const vector<tuple<size_t, size_t, string>> &edits) {
        j.BeginObject();
        j.Member("title", title);
        j.Member("kind", kind);
        if (d) {
            j.Key("diagnostics");
            j.BeginArray();
            WriteJson(j, *d);
            j.EndArray();
        }
        if (preferred) j.Member("isPreferred", true);
        j.Key("edit");
        j.BeginObject();
        j.Key("changes");
        j.BeginObject();
        j.Key(f.uri);
        j.BeginArray();
        for (auto &[s, e, nt] : edits) WriteTextEdit(j, f.text, s, e, nt);
        j.EndArray();
        j.EndObject();
        j.EndObject();
        j.EndObject();
    };
    auto action = [&](const string &title, const char *kind, const Json *d, bool preferred,
                      const vector<tuple<size_t, size_t, string>> &edits) {
        actionin(*loc.fi, title, kind, d, preferred, edits);
    };
    // The fix the checker recorded with a diagnostic, in the analysis of
    // whichever root reported it.
    auto declarationfix = [&](const Json &d, string_view message, size_t start) {
        for (auto &r : ws.roots) {
            if (!r->analysis) continue;
            auto &ran = *r->analysis;
            for (auto &e : ran.diags) {
                if (e.fix.name.empty() || message.substr(0, e.message.size()) != e.message ||
                    e.where.fileidx < 0 || e.where.fileidx >= (int)ran.files.size() ||
                    ran.files[(size_t)e.where.fileidx].uri != loc.fi->uri ||
                    t.OffsetOf(e.where.line, e.where.col) != (int64_t)start) continue;
                auto edit = EditOfFix(ran, e.fix);
                if (!edit.at.Known()) continue;
                actionin(ran.files[(size_t)edit.at.fileidx], edit.title, "quickfix", &d, true,
                         { { edit.at.start, edit.at.start + edit.len, edit.text } });
                return;
            }
        }
    };
    j.BeginArray();
    // Whether a diagnostic asked about is a redundant `&`: the action fixing
    // all of them is offered next to its own fix, not next to others'.
    auto redundant = false;
    if (wants("quickfix") && diags && diags->kind == Json::ARRAY) {
        for (auto &d : diags->arr) {
            auto message = JsonStr(d.Get("message"));
            auto range = d.Get("range");
            if (!range) continue;
            auto start = offsetOf(range->Get("start")), end = offsetOf(range->Get("end"));
            if (IsRedundantRef(message)) {
                auto amp = RedundantAmpersandAt(text, start);
                if (amp != string_view::npos) {
                    action("Remove the redundant `&`", "quickfix", &d, true, { { amp, amp + 1, "" } });
                    redundant = true;
                }
                continue;
            }
            declarationfix(d, message, start);
            auto u = UnknownNameIn(message);
            if (u.kind == UnknownName::NONE) continue;
            // After a `.`: a member, or a field read through one (`p.f`);
            // a struct literal's field (`P { f: 1 }`) has none.
            auto member = u.kind == UnknownName::MEMBER ||
                          (u.kind == UnknownName::FIELD && (message.substr(0, 7) == "struct " ||
                                                            message.substr(0, 8) == "variant "));
            auto at = SpellingOf(text, start, end, u.name, member);
            if (at == string_view::npos) continue;
            auto first = true;
            for (auto &n : NearNames(u.name, NamesLike(loc, u, at))) {
                action(cat("Change to `", n, "`"), "quickfix", &d, first, { { at, at + u.name.size(), n } });
                first = false;
            }
        }
    }
    auto asked = only && only->kind == Json::ARRAY;
    if (wants("source.fixAll.goose") && (asked || redundant)) {
        vector<tuple<size_t, size_t, string>> edits;
        set<size_t> seen;
        for (auto &d : an.diags) {
            if (!d.warning || d.where.fileidx != loc.fi->fileidx || !IsRedundantRef(d.message)) continue;
            auto off = t.OffsetOf(d.where.line, max(d.where.col, 1));
            if (off < 0) continue;
            auto amp = RedundantAmpersandAt(text, (size_t)off);
            if (amp != string_view::npos && seen.insert(amp).second) edits.push_back({ amp, amp + 1, "" });
        }
        if (edits.size() > (asked ? 0u : 1u)) action("Remove every redundant `&`", "source.fixAll.goose", nullptr, false, edits);
    }
    j.EndArray();
    return true;
}

}  // namespace goose
