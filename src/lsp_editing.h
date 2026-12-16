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

// A single-edit quick fix targeting a file in the analysis.
struct QuickFixEdit {
    int fileidx = -1;
    size_t start = 0, end = 0;
    string newtext;
    string title;
    bool Valid() const { return fileidx >= 0; }
};

// Advances `i` past whitespace and `//` or nested `/* ... */` comments, up to `limit`.
inline void SkipWsAndComments(string_view text, size_t &i, size_t limit) {
    while (i < limit) {
        auto c = text[i];
        if (c == ' ' || c == '\t' || c == '\r' || c == '\n') { i++; continue; }
        if (c == '/' && i + 1 < limit && text[i + 1] == '/') {
            i += 2;
            while (i < limit && text[i] != '\n') i++;
            continue;
        }
        if (c == '/' && i + 1 < limit && text[i + 1] == '*') {
            i += 2;
            for (int depth = 1; i < limit && depth > 0; ) {
                if (i + 1 < limit && text[i] == '/' && text[i + 1] == '*') { depth++; i += 2; }
                else if (i + 1 < limit && text[i] == '*' && text[i + 1] == '/') { depth--; i += 2; }
                else i++;
            }
            continue;
        }
        break;
    }
}

// The byte offset of the `let` keyword in `vd` (handling `reusable let` and
// `reusable[] let`, with any whitespace or comments between tokens), or npos
// if `vd` is not a plain `let` declaration (`var`, `const`, or synthesized).
inline size_t LetKeywordAt(const Analysis &an, const FileIndex &fi, const VarDecl *vd) {
    if (!vd || vd->isvar || vd->isconst || vd->results || vd->names.empty()) return string_view::npos;
    if (vd->line.fileidx != fi.fileidx || vd->line.line <= 0) return string_view::npos;
    auto start = fi.text.OffsetOf(vd->line.line, vd->line.col);
    auto limit = an.OffsetOfView(fi.fileidx, vd->names[0]);
    if (start < 0 || limit < 0 || start >= limit) return string_view::npos;
    auto text = fi.text.text;
    auto i = (size_t)start, end = (size_t)limit;
    while (i < end) {
        SkipWsAndComments(text, i, end);
        if (i >= end) break;
        if (IsIdentStart(text[i])) {
            auto wstart = i;
            while (i < end && IsIdentCont(text[i])) i++;
            auto word = text.substr(wstart, i - wstart);
            if (word == "let") return wstart;
            if (word == "reusable") continue;
            return string_view::npos;
        }
        if (text[i] == '[' || text[i] == ']') { i++; continue; }
        return string_view::npos;
    }
    return string_view::npos;
}

// Whether a type (or the pointee of a reference/slice type) is `const`.
inline bool IsConstType(const TypeExpr *t) {
    if (!t) return false;
    if (t->cq) return true;
    if (t->kind == TY_REF && t->ref) return IsConstType(t->ref->sub);
    if (t->kind == TY_SLICE) return IsConstType(t->sub);
    return false;
}

// Whether an expression reads from a `const` variable, field, slice, or
// reference, or a read-only specialization of a reference/slice variable
// (checking all clones plus `VarDef::type`, `VarDef::ref.writable`, and
// `Field::type` as well as `exprtype`, since `LoadType` strips `const` from
// non-reference value expressions).
inline bool IsConstExpr(const Analysis &an, const Node *expr) {
    for (auto cur = expr; cur; ) {
        if (an.Find(cur, [](const Node *n) { return IsConstType(n->exprtype); })) return true;
        if (auto id = Is<Ident>(cur)) {
            return an.Find(id, [](const Node *n) {
                auto x = Is<Ident>(n);
                if (!x || !x->vdef || !x->vdef->type) return false;
                auto t = x->vdef->type;
                return IsConstType(t) ||
                       ((t->kind == TY_REF || t->kind == TY_SLICE) && !x->vdef->ref.writable);
            }) != nullptr;
        }
        if (auto d = Is<Dot>(cur)) {
            if (an.Find(d, [](const Node *n) {
                auto x = Is<Dot>(n);
                if (!x || x->fieldidx < 0) return false;
                auto f = FieldOfDot(x);
                return f && IsConstType(f->type);
            })) return true;
            cur = d->obj;
            continue;
        }
        if (auto ix = Is<Index>(cur)) { cur = ix->obj; continue; }
        if (auto sl = Is<SliceExpr>(cur)) { cur = sl->obj; continue; }
        return false;
    }
    return false;
}

// The declaration `Ident` resolves to via `DefinitionOf`, or an unknown Place.
inline Place IdentDefinition(const Located &loc, const Ident *id) {
    if (!id || id->line.fileidx != loc.fi->fileidx || id->line.line <= 0) return {};
    auto off = loc.fi->text.OffsetOf(id->line.line, id->line.col);
    if (off < 0) return {};
    auto occ = loc.fi->At((size_t)off);
    if (!occ || occ->kind != Occurrence::IDENT || occ->node != id) return {};
    return DefinitionOf(loc, *occ);
}

// The `lval` expressions of the innermost `Assign` or `IncDec` at `start`
// (including siblings at the exact same span for multi-target `a, b = f()`).
inline vector<const Node *> InnermostAssignLvals(const FileIndex &fi, size_t start) {
    vector<const Node *> out;
    auto spans = fi.SpansAt(start);
    bool found = false;
    size_t fstart = 0, fend = 0;
    for (auto it = spans.rbegin(); it != spans.rend(); ++it) {
        const Node *lval = nullptr;
        if (auto a = Is<Assign>((*it)->node)) lval = a->lval;
        else if (auto inc = Is<IncDec>((*it)->node)) lval = inc->lval;
        if (!lval) continue;
        if (!found) {
            found = true;
            fstart = (*it)->start;
            fend = (*it)->end;
        } else if ((*it)->start != fstart || (*it)->end != fend) {
            break;
        }
        out.push_back(lval);
    }
    return out;
}

// Quick fix replacing `let` with `var` on the declaration a diagnostic is
// about: assigning/rebinding a `let` local or global (including delayed-init
// `let`), `let x = []`, `reusable let` / `reusable[] let`, or a `let` global
// named as a relative-reference pool. Never rewrites `const` declarations,
// parameters, binders, or `struct` `let` fields.
inline QuickFixEdit LetToVarFix(const Located &loc, string_view message, size_t start, size_t end) {
    auto &an = *loc.an;
    auto starts = [&](string_view p) { return message.size() >= p.size() && message.substr(0, p.size()) == p; };
    auto makeFix = [&](int fileidx, const VarDecl *vd) -> QuickFixEdit {
        if (fileidx < 0 || fileidx >= (int)an.files.size()) return {};
        auto &tfi = an.files[(size_t)fileidx];
        auto kw = LetKeywordAt(an, tfi, vd);
        if (kw == string_view::npos) return {};
        return { fileidx, kw, kw + 3, "var", "Change `let` to `var`" };
    };
    auto fromPlace = [&](Place target) -> QuickFixEdit {
        if (!target.Known() || target.fileidx >= (int)an.files.size()) return {};
        auto &tfi = an.files[(size_t)target.fileidx];
        auto decl = tfi.At(target.start);
        if (!decl || (decl->kind != Occurrence::LOCAL && decl->kind != Occurrence::GLOBAL)) return {};
        return makeFix(target.fileidx, Is<VarDecl>(decl->node));
    };

    // Declaration-anchored errors: `let x = []` and `reusable[[]] let ...`.
    if (starts("a let bound to [] can never receive elements") ||
        message == "reusable requires var" || message == "reusable[] requires var") {
        auto spans = loc.fi->SpansAt(start);
        for (auto it = spans.rbegin(); it != spans.rend(); ++it)
            if (auto vd = Is<VarDecl>((*it)->node)) return makeFix(loc.fi->fileidx, vd);
        return {};
    }

    // `in <pool>: a relative reference's pool must be a var (§3.9)`
    if (starts("in ")) {
        constexpr string_view kPoolVar = ": a relative reference's pool must be a var";
        if (auto at = message.find(kPoolVar); at != string_view::npos && at > 3) {
            auto pool = message.substr(3, at - 3);
            if (auto dot = pool.find('.'); dot != string_view::npos) pool = pool.substr(0, dot);
            auto want = LeafOf(pool);
            // ValidatePool anchors the diagnostic at the TY_REF's `t->line`.
            // Match that exact TY_REF STORAGE occurrence first (handling
            // module-qualified pools like `mod::pool_state.items` and multiline
            // types), falling back to the nearest matching STORAGE occurrence
            // on the diagnostic's line(s).
            auto text = loc.fi->text.text;
            auto from = start;
            while (from > 0 && text[from - 1] != '\n') from--;
            auto stop = text.find('\n', max(start, end));
            if (stop == string_view::npos) stop = text.size();
            const Occurrence *exact = nullptr, *after = nullptr, *before = nullptr;
            for (auto &occ : loc.fi->occs) {
                if (occ.kind != Occurrence::STORAGE || occ.index || !occ.type || occ.type->kind != TY_REF)
                    continue;
                if (LeafOf(occ.name) != want) continue;
                auto &tl = occ.type->line;
                if (tl.fileidx == loc.fi->fileidx && tl.line > 0) {
                    auto toff = loc.fi->text.OffsetOf(tl.line, tl.col);
                    if (toff >= 0 && (size_t)toff >= start && (size_t)toff <= max(start, end)) {
                        exact = &occ;
                        break;
                    }
                }
                if (occ.start >= from && occ.start + occ.len <= stop) {
                    if (occ.start >= start) { if (!after) after = &occ; }
                    else before = &occ;
                }
            }
            if (auto occ = exact ? exact : (after ? after : before))
                return fromPlace(DefinitionOf(loc, *occ));
        }
        return {};
    }

    // `cannot assign to let <name>...` / `cannot rebind let <name>...`
    string_view name;
    auto parseLetName = [&](string_view prefix, bool allow_bare) {
        if (!starts(prefix)) return false;
        auto rest = message.substr(prefix.size());
        size_t n = 0;
        while (n < rest.size() && (IsIdentCont(rest[n]) || rest[n] == ':')) n++;
        if (!n) return false;
        auto tail = rest.substr(n);
        if ((allow_bare && tail.empty()) || tail == " (§4.4)" ||
            (tail.size() >= 15 && tail.substr(0, 15) == ", which may be ")) {
            name = rest.substr(0, n);
            return true;
        }
        return false;
    };
    if (!parseLetName("cannot assign to let ", false) && !parseLetName("cannot rebind let ", true)) return {};

    for (auto lval : InnermostAssignLvals(*loc.fi, start)) {
        if (auto id = Is<Ident>(lval); id && LeafOf(id->name) == LeafOf(name))
            if (auto fix = fromPlace(IdentDefinition(loc, id)); fix.Valid()) return fix;
    }
    return {};
}

// The `MatchExpr` enclosing a match-arm `Occurrence::BINDER` (which may live
// directly in the `MatchExpr` or in a `const for`/`const if` inside its arms).
inline const MatchExpr *EnclosingMatch(const FileIndex &fi, const Occurrence &decl) {
    if (auto m = Is<MatchExpr>(decl.node)) return m;
    if (!Is<ConstFor>(decl.node) && !Is<ConstIf>(decl.node)) return nullptr;
    auto spans = fi.SpansAt(decl.start);
    for (auto it = spans.rbegin(); it != spans.rend(); ++it)
        if (auto m = Is<MatchExpr>((*it)->node)) return m;
    return nullptr;
}

// Unwraps field/index accesses from `expr` to its base `Ident`, returning null
// if binding the root with `&` would not make the write valid:
// - for a whole-value write (`=`, compound assignment, `++`/`--`), ending at a
//   `let` struct/variant field (`Field::isconst`) remains invalid (§4.4). Note
//   that in Goose (§4.4, `TypeCheck::ResolveMemberLValue`), `let` on an
//   intermediate field forbids only assigning that field as a whole; writing a
//   mutable sub-field or element inside it (e.g., `p.inner.x = 2` for
//   `let inner: Pt`) is valid once `p` is bound by reference (`&p`).
// - passing through any `const` value, field (`const f: T` / `let f: const T`),
//   slice, reference, or read-only specialization along the full field/index
//   path (`IsConstExpr`) forbids all writes inside its contents (§9.5).
inline const Ident *WritablePathBase(const Analysis &an, const Node *expr, bool whole_write) {
    if (whole_write) {
        if (auto d = Is<Dot>(expr)) {
            if (an.Find(d, [](const Node *n) {
                auto x = Is<Dot>(n);
                if (!x || x->fieldidx < 0) return false;
                auto f = FieldOfDot(x);
                return f && f->isconst;
            })) return nullptr;
        }
    }
    if (IsConstExpr(an, expr)) return nullptr;
    auto cur = expr;
    while (cur) {
        if (auto d = Is<Dot>(cur)) { cur = d->obj; continue; }
        if (auto ix = Is<Index>(cur)) { cur = ix->obj; continue; }
        return Is<Ident>(cur);
    }
    return nullptr;
}

// Quick fix inserting `&` before a by-value `for` or `match` binder when a
// diagnostic requires binding by reference: writing a copy binder, mutating
// through a copy binder via a builtin (`.push`, `format`, `to_bytes`, ...),
// matching a payload containing self-relative references, or iterating
// elements containing relative references or linear values.
inline QuickFixEdit ByRefBindFix(const Located &loc, string_view message, size_t start, size_t) {
    auto &an = *loc.an;
    auto starts = [&](string_view p) { return message.size() >= p.size() && message.substr(0, p.size()) == p; };
    auto makeBinderFix = [&](int fileidx, size_t bstart, bool require_writable) -> QuickFixEdit {
        if (fileidx < 0 || fileidx >= (int)an.files.size()) return {};
        auto &tfi = an.files[(size_t)fileidx];
        auto decl = tfi.At(bstart);
        if (!decl || decl->kind != Occurrence::BINDER || decl->isvar || decl->name.empty()) return {};
        if (decl->start > 0 && tfi.text.text[decl->start - 1] == '&') return {};
        auto forEachClone = [&](const Node *n, auto fn) {
            fn(n);
            if (auto it = an.clones.find(n); it != an.clones.end())
                for (auto c : it->second) fn(c);
        };
        if (auto fl = Is<ForLoop>(decl->node)) {
            if (decl->index != 0) return {};   // Never the loop index binder.
            if (require_writable) {
                bool checked = false, all_writable = true;
                forEachClone(fl, [&](const Node *n) {
                    if (auto c = Is<ForLoop>(n); c && (c->iterkind == IK_ARRAY || c->iterkind == IK_SLICE)) {
                        checked = true;
                        if (!c->iterwritable) all_writable = false;
                    }
                });
                if (!checked || !all_writable) return {};
            }
        } else if (auto m = EnclosingMatch(tfi, *decl)) {
            bool checked = false, all_byrefok = true, all_writable = true;
            forEachClone(m, [&](const Node *n) {
                if (auto c = Is<MatchExpr>(n); c && c->scrutinee && c->scrutinee->exprtype) {
                    checked = true;
                    if (!c->byrefok) all_byrefok = false;
                    if (!c->scrutineewritable) all_writable = false;
                }
            });
            // Fixed-mode and resizable enums cannot bind payloads by reference (§3.5).
            if (checked && !all_byrefok) return {};
            if (require_writable && (!checked || !all_writable)) return {};
        } else {
            return {};
        }
        return { fileidx, decl->start, decl->start, "&",
                 cat("Bind `", decl->name, "` by reference (`&", decl->name, "`)") };
    };

    // `cannot write <name>: a by-value binding is a copy of the element; bind it by reference (&<name>)...`
    if (starts("cannot write ")) {
        constexpr string_view kCopyMid = ": a by-value binding is a copy of the element; bind it by reference (&";
        if (auto mid = message.find(kCopyMid, 13); mid != string_view::npos && mid > 13) {
            auto name = message.substr(13, mid - 13);
            for (auto lval : InnermostAssignLvals(*loc.fi, start)) {
                auto id = WritablePathBase(an, lval, true);
                if (!id || id->name != name) continue;
                auto target = IdentDefinition(loc, id);
                if (target.Known())
                    if (auto fix = makeBinderFix(target.fileidx, target.start, true); fix.Valid()) return fix;
            }
        }
        return {};
    }

    // `payload of <Variant> contains self-relative references; bind it by reference (&<name>)`
    if (starts("payload of ")) {
        constexpr string_view kPayloadMid = " contains self-relative references; bind it by reference (&";
        if (auto mid = message.find(kPayloadMid); mid != string_view::npos && message.back() == ')') {
            auto nstart = mid + kPayloadMid.size();
            if (nstart < message.size() - 1) {
                auto name = message.substr(nstart, message.size() - 1 - nstart);
                auto spans = loc.fi->SpansAt(start);
                auto inSpans = [&](const Node *n) {
                    for (auto s : spans) if (s->node == n) return true;
                    return false;
                };
                for (auto it = spans.rbegin(); it != spans.rend(); ++it) {
                    vector<const vector<MatchArm> *> lists;
                    if (auto m = Is<MatchExpr>((*it)->node)) lists.push_back(&m->arms);
                    else if (auto cf = Is<ConstFor>((*it)->node)) lists.push_back(&cf->arms);
                    else if (auto ci = Is<ConstIf>((*it)->node))
                        for (auto &br : ci->branches) lists.push_back(&br.arms);
                    for (auto arms : lists) {
                        for (auto &arm : *arms) {
                            if (arm.pat.byref || arm.pat.binder != name) continue;
                            auto off = an.OffsetOfView(loc.fi->fileidx, arm.pat.binder);
                            if (off < 0) continue;
                            auto bstart = (size_t)off, bend = bstart + arm.pat.binder.size();
                            // The checker anchors this error at `arm.body`, while a client
                            // or binder-anchored diagnostic may point at the binder or pattern.
                            auto atArm = (arm.body && inSpans(arm.body)) ||
                                         (start >= bstart && start <= bend);
                            if (!atArm) {
                                for (auto &item : arm.pat.items) {
                                    if (item.lo && inSpans(item.lo)) {
                                        atArm = true;
                                        break;
                                    }
                                }
                            }
                            if (!atArm) continue;
                            return makeBinderFix(loc.fi->fileidx, bstart, false);
                        }
                    }
                }
            }
        }
        return {};
    }

    // `for` loop errors requiring `&x`: elements containing relative references or linear values.
    if (message == "elements containing relative references require the &x binding form (copies are not supported)" ||
        (starts("elements holding linear values (") &&
         message.find(") are not copied: bind them by reference, as for &") != string_view::npos)) {
        auto spans = loc.fi->SpansAt(start);
        for (auto it = spans.rbegin(); it != spans.rend(); ++it) {
            if (auto fl = Is<ForLoop>((*it)->node)) {
                if (fl->byref || fl->var.empty()) return {};
                auto off = an.OffsetOfView(loc.fi->fileidx, fl->var);
                if (off >= 0) return makeBinderFix(loc.fi->fileidx, (size_t)off, false);
                return {};
            }
        }
        return {};
    }

    // Mutating builtin call on a by-value `for`/`match` binder:
    // `cannot .<op> through a non-writable value (...)` or `cannot append through a non-writable value (...)`.
    auto isMemberWrite = starts("cannot .") && message.find(" through a non-writable value (") != string_view::npos;
    auto isAppendWrite = starts("cannot append through a non-writable value (");
    if (isMemberWrite || isAppendWrite) {
        auto spans = loc.fi->SpansAt(start);
        for (auto it = spans.rbegin(); it != spans.rend(); ++it) {
            auto c = Is<Call>((*it)->node);
            if (!c) continue;
            auto args = c->ArgNodes();
            auto recv = isAppendWrite ? (args.size() >= 2 ? args[1] : nullptr)
                                      : (!args.empty() ? args[0] : nullptr);
            auto id = WritablePathBase(an, recv, false);
            if (!id) return {};
            auto target = IdentDefinition(loc, id);
            return target.Known() ? makeBinderFix(target.fileidx, target.start, true) : QuickFixEdit {};
        }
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
//   - immutable `let` diagnostics (assign/rebind, `let x = []`, `reusable let`,
//     `let` relative-reference pool): replace `let` with `var` at the
//     declaration;
//   - by-value `for`/`match` binder diagnostics (writes/mutating builtins on a
//     copy binder, self-relative or linear payloads/elements): insert `&`
//     before the binder;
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
    // An action with edits in `tfi`, for the diagnostic `d`.
    auto actionIn = [&](const FileIndex &tfi, const string &title, const char *kind, const Json *d,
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
        j.Key(tfi.uri);
        j.BeginArray();
        for (auto &[s, e, nt] : edits) WriteTextEdit(j, tfi.text, s, e, nt);
        j.EndArray();
        j.EndObject();
        j.EndObject();
        j.EndObject();
    };
    auto action = [&](const string &title, const char *kind, const Json *d, bool preferred,
                      const vector<tuple<size_t, size_t, string>> &edits) {
        actionIn(*loc.fi, title, kind, d, preferred, edits);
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
            if (auto fix = LetToVarFix(loc, message, start, end); fix.Valid()) {
                actionIn(an.files[(size_t)fix.fileidx], fix.title, "quickfix", &d, true,
                         { { fix.start, fix.end, fix.newtext } });
                continue;
            }
            if (auto fix = ByRefBindFix(loc, message, start, end); fix.Valid()) {
                actionIn(an.files[(size_t)fix.fileidx], fix.title, "quickfix", &d, true,
                         { { fix.start, fix.end, fix.newtext } });
                continue;
            }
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
