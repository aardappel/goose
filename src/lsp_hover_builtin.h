// Goose compiler — the language server's hover where no occurrence is
// (docs/design/language_server.md §6): on an `import`, the module's
// leading comment and declarations; on a builtin scalar type's name, its
// size and range (spec §3.1); on a type's suffix, the kind of type it makes
// (spec §3.3, §3.8 to §3.10). Each text is a line that names its spec
// section, where the rules are; test/lsp_protocol.py checks the integer
// ranges and that every section cited is one the spec has.
#pragma once

namespace goose {

// The builtin scalar types (spec §3.1): what hover and completion say of
// each.
struct ScalarTypeDoc { const char *name, *summary; };
inline const ScalarTypeDoc *ScalarTypeDocOf(string_view name) {
    static const ScalarTypeDoc docs[] = {
        { "i8",  "8-bit signed integer: `-128` to `127`." },
        { "i16", "16-bit signed integer: `-32768` to `32767`." },
        { "i32", "32-bit signed integer: `-2147483648` to `2147483647`." },
        { "i64", "64-bit signed integer: `-9223372036854775808` to `9223372036854775807`." },
        { "u8",  "8-bit unsigned integer: `0` to `255`." },
        { "u16", "16-bit unsigned integer: `0` to `65535`." },
        { "u32", "32-bit unsigned integer: `0` to `4294967295`." },
        { "u64", "64-bit unsigned integer: `0` to `18446744073709551615`." },
        { "f32", "IEEE 754 single-precision float, 4 bytes." },
        { "f64", "IEEE 754 double-precision float, 8 bytes." },
        { "bool", "`true` or `false`, 1 byte." },
        { "varint", "Variable-length integer storage, LEB128: 1 to 10 bytes." },
    };
    for (auto &d : docs)
        if (name == d.name) return &d;
    return nullptr;
}

inline string ScalarTypeDocText(const ScalarTypeDoc &d) {
    return cat(d.summary, string_view(d.name) == "varint" ? " Spec §3.6." : " Spec §3.1.");
}

// A type's suffix (`[>..]`, `[:]`, `&`, `?` and the rest), from the text:
// none of them is an occurrence. `[` to `]`, or the one character, at
// [start, end); the base type's name starts at `base`.
struct TypeSuffix { size_t base = 0, start = 0, end = 0; };

// The bracketed part of a type the position is on, or the `&` or `?` after
// a type, where what precedes it is a type: a builtin scalar, a declared
// struct, enum or alias, or a name in capitals (a type parameter), with any
// suffixes between. Not an index expression (`a[3]`): `a` names no type.
inline bool TypeSuffixAt(const Located &loc, TypeSuffix &s) {
    string_view text = loc.fi->text.text;
    auto at = loc.offset;
    if (at >= text.size()) return false;
    auto isname = [](char c) { return IsIdentCont(c); };
    // The suffix the position is in.
    if (text[at] == '&' || text[at] == '?') {
        s.start = at;
        s.end = at + 1;
        // A relative reference: `&<u8>`, `&<u8 in pool>`.
        if (text[at] == '&' && at + 1 < text.size() && text[at + 1] == '<') {
            auto close = text.find('>', at);
            if (close == string_view::npos || text.substr(at, close - at).find('\n') != string_view::npos)
                return false;
            s.end = close + 1;
        }
    } else {
        auto open = text[at] == ']' && at > 0 ? at - 1 : at;
        while (open > 0 && text[open] != '[' && text[open] != ']' && text[open] != '\n' && at - open < 40) open--;
        if (text[open] != '[') return false;
        auto close = text.find(']', open);
        if (close == string_view::npos || close < at || text.substr(open, close - open).find('\n') != string_view::npos)
            return false;
        s.start = open;
        s.end = close + 1;
    }
    // Back over earlier suffixes to the base name.
    auto p = s.start;
    while (p > 0) {
        auto c = text[p - 1];
        if (c == '?' || c == '&') { p--; continue; }
        if (c == ']') {
            auto open = text.rfind('[', p - 1);
            if (open == string_view::npos) return false;
            p = open;
            continue;
        }
        if (c == '>') {
            // A relative reference's `&<...>`, or a generic's arguments
            // (`Box<i64>`, `Map<K, V<T>>`): back to the matching `<`, on
            // this line.
            auto depth = 0;
            auto q = p;
            while (q > 0 && text[q - 1] != '\n') {
                q--;
                if (text[q] == '>') depth++;
                else if (text[q] == '<' && !--depth) break;
            }
            if (depth || text[q] != '<') return false;
            p = q > 0 && text[q - 1] == '&' ? q - 1 : q;
            if (text[p] == '<') break;   // Generic arguments: the name is before them.
            continue;
        }
        break;
    }
    // The name, qualified (`ns::Name`, `::Name`): names joined by `::`,
    // never a lone `:` (`p:Point[]`'s `p:` is a parameter's).
    auto e = p;
    for (;;) {
        while (p > 0 && isname(text[p - 1])) p--;
        if (p >= 2 && text[p - 1] == ':' && text[p - 2] == ':') { p -= 2; continue; }
        break;
    }
    auto qualified = p;   // With a leading `::`, for the header.
    while (p < e && text[p] == ':') p++;
    if (p == e || !IsIdentStart(text[p])) return false;
    // A builtin scalar's name is a keyword, never a value; any other name
    // must be one the analysis saw written as a type (a `TYPE` occurrence:
    // a struct, enum, alias or type parameter named in a type), not a
    // value that happens to be spelled like one (`M[1]`).
    auto name = LeafOf(text.substr(p, e - p));
    auto istype = ScalarTypeDocOf(name) != nullptr;
    if (!istype) {
        auto occ = loc.fi->At(e - 1);
        istype = occ && occ->kind == Occurrence::TYPE && occ->start + occ->len == e;
    }
    if (!istype) return false;
    s.base = qualified;
    return true;
}

// What a type suffix makes of the type before it (spec §3.3, §3.8, §3.10).
inline string TypeSuffixDoc(string_view suffix) {
    auto inner = suffix.size() >= 2 && suffix[0] == '[' ? suffix.substr(1, suffix.size() - 2) : string_view();
    string trimmed;
    for (auto c : inner) if (c != ' ' && c != '\t') trimmed += c;
    if (suffix == "&") return "A reference. Spec §3.8.";
    if (suffix == "?") return "An optional: a nullable reference. Spec §3.8.";
    if (suffix.substr(0, 2) == "&<") return "A relative reference: an offset instead of an address. Spec §3.9.";
    if (trimmed.empty()) return "A variable-size array: its length is chosen at construction. Spec §3.3.";
    if (trimmed == ">..") return "A grow-only resizable array. Spec §3.3, §5.1.";
    if (trimmed == ">..<") return "A grow-shrink resizable array. Spec §3.3, §5.2.";
    if (trimmed == "..") return "A capacity array: its capacity is chosen at construction. Spec §3.3, §5.3.";
    if (trimmed.substr(0, 2) == "..") return cat("A limited array of capacity `", trimmed.substr(2), "`. Spec §3.3, §5.3.");
    if (trimmed == ":") return "A slice: a reference to a run of elements, and their count. Spec §3.10.";
    if (trimmed == "u8" || trimmed == "u16" || trimmed == "u32" || trimmed == "u64" || trimmed == "varint")
        return cat("A variable-size array with a `", trimmed, "` length. Spec §3.3.");
    return cat("A fixed-size array of `", trimmed, "` elements. Spec §3.3.");
}

// The first paragraph of the comment a file starts with, as text: its `//`
// lines up to a blank `//` line or the first line that is not one.
inline string LeadingComment(string_view text) {
    if (text.substr(0, 3) == "\xEF\xBB\xBF") text.remove_prefix(3);
    string out;
    size_t at = 0;
    while (at < text.size()) {
        auto end = text.find('\n', at);
        if (end == string_view::npos) end = text.size();
        auto line = text.substr(at, end - at);
        while (!line.empty() && (line.back() == '\r' || line.back() == ' ')) line.remove_suffix(1);
        auto lead = line.find_first_not_of(" \t");
        if (lead == string_view::npos || line.substr(lead, 2) != "//") break;
        line.remove_prefix(lead + 2);
        if (!line.empty() && line[0] == ' ') line.remove_prefix(1);
        if (line.empty()) {
            if (!out.empty()) break;
        } else {
            Append(out, out.empty() ? "" : " ", line);
        }
        at = end + 1;
    }
    return out;
}

// What a module file declares at its top: its functions (each name once),
// structs, enums and aliases, a line of each kind, the first dozen names
// of it.
inline string ModuleDeclarations(const Analysis &an, int fileidx) {
    auto &ast = *an.ast;
    auto line = [](const char *what, vector<string> names) {
        if (names.empty()) return string();
        sort(names.begin(), names.end());
        names.erase(unique(names.begin(), names.end()), names.end());
        string s = cat("**", what, "** (", names.size(), "): ");
        for (size_t i = 0; i < names.size() && i < 12; i++) Append(s, i ? ", " : "", "`", names[i], "`");
        if (names.size() > 12) Append(s, ", and ", names.size() - 12, " more");
        return s;
    };
    vector<string> fns, structs, enums, aliases;
    for (auto sf : ast.functions)
        if (sf->line.fileidx == fileidx && !sf->name.empty() && IsIdentStart(sf->name[0]) && sf->name[0] != '_' &&
            sf->qname.find("detail::") == string_view::npos)   // Helpers, as `bits_detail::`.
            fns.push_back(string(sf->qname));
    for (auto st : ast.structs)
        if (!st->unknown && st->line.fileidx == fileidx) structs.push_back(string(st->qname));
    for (auto en : ast.enums)
        if (en->line.fileidx == fileidx) enums.push_back(string(en->qname));
    for (auto al : ast.aliases)
        if (al->line.fileidx == fileidx) aliases.push_back(string(al->qname));
    string out;
    for (auto &l : { line("Functions", fns), line("Structs", structs), line("Enums", enums),
                     line("Types", aliases) })
        if (!l.empty()) Append(out, out.empty() ? "" : "\n\n", l);
    return out;
}

// Hover on an `import` line: the import as written, the file it resolved
// to, the first paragraph of the comment its file starts with, and what it
// declares. The range is the
// import's name.
inline bool ImportHover(const Located &loc, HoverText &h, size_t &start, size_t &end) {
    auto &an = *loc.an;
    for (auto &imp : an.ast->imports) {
        auto [s, e] = ExtentIn(*loc.fi, imp.line, imp.end);
        if (s < 0 || (int64_t)loc.offset < s || (int64_t)loc.offset > e) continue;
        string_view text = loc.fi->text.text;
        auto written = text.substr((size_t)s, (size_t)(e - s));
        while (!written.empty() && (written.back() == ' ' || written.back() == '\r' || written.back() == '\n'))
            written.remove_suffix(1);
        h.header = string(written);
        // The name: the dotted path after `import`.
        auto ns = (size_t)s + 6;
        while (ns < (size_t)e && (text[ns] == ' ' || text[ns] == '\t' || text[ns] == '\r' ||
                                  text[ns] == '\n' || text[ns] == '.')) ns++;
        auto ne = ns;
        while (ne < (size_t)e && (IsIdentCont(text[ne]) || text[ne] == '.')) ne++;
        start = ns;
        end = ne > ns ? ne : (size_t)e;
        auto f = an.FileOf(PathKey(imp.path));
        auto path = f >= 0 ? PathOfUri(an.files[(size_t)f].uri) : imp.path;
        h.doc = f >= 0 ? LeadingComment(an.files[(size_t)f].text.text) : string();
        if (f >= 0)
            if (auto decls = ModuleDeclarations(an, f); !decls.empty())
                Append(h.doc, h.doc.empty() ? "" : "\n\n", decls);
        Append(h.doc, h.doc.empty() ? "" : "\n\n", "`", path, "`");
        if (f < 0) Append(h.doc, " (not analyzed yet)");
        return true;
    }
    return false;
}

// Whether an offset is in a comment or a literal, by a scan of the text
// from its start (SkipCommentOrLiteral).
inline bool InCommentOrLiteral(string_view text, size_t offset) {
    for (size_t i = 0; i < text.size() && i <= offset;) {
        auto e = SkipCommentOrLiteral(text, i);
        if (e == i) {
            i++;
        } else {
            if (offset < e) return true;
            i = e;
        }
    }
    return false;
}

// Hover where no occurrence is: an import, a builtin scalar type's name, or
// a type's suffix; never in a comment or a literal, where such words are
// prose.
inline bool HoverWithoutOccurrence(const Located &loc, HoverText &h, size_t &start, size_t &end) {
    if (ImportHover(loc, h, start, end)) return true;
    auto &t = loc.fi->text.text;
    if (InCommentOrLiteral(t, loc.offset)) return false;
    auto ws = loc.offset;
    while (ws > 0 && IsIdentCont(t[ws - 1])) ws--;
    auto we = loc.offset;
    while (we < t.size() && IsIdentCont(t[we])) we++;
    // A scalar's name under the cursor; not the character after it, which
    // may be its suffix (`i64[:]`).
    auto onword = loc.offset < t.size() && IsIdentCont(t[loc.offset]);
    if (auto d = onword ? ScalarTypeDocOf(string_view(t).substr(ws, we - ws)) : nullptr) {
        // Not a member named like one (`x.i64`) or a namespaced name.
        if (!(ws > 0 && (t[ws - 1] == '.' || (ws > 1 && t[ws - 1] == ':' && t[ws - 2] == ':')))) {
            h.header = cat("type ", d->name);
            h.doc = ScalarTypeDocText(*d);
            start = ws;
            end = we;
            return true;
        }
    }
    TypeSuffix s;
    if (TypeSuffixAt(loc, s)) {
        auto full = string_view(t).substr(s.base, s.end - s.base);
        auto suffix = string_view(t).substr(s.start, s.end - s.start);
        h.header = cat("type ", full);
        h.doc = TypeSuffixDoc(suffix);
        start = s.start;
        end = s.end;
        return true;
    }
    return false;
}

}  // namespace goose
