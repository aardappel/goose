// Goose compiler — the language server's hover where no occurrence is
// (docs/design/language_server.md §6): on an `import`, the module's
// documentation and declarations; on a builtin scalar type's name, its
// size, range and rules (spec §3.1); on a type's suffix, what that kind of
// type is (spec §3.3, §3.8 to §3.10). The texts are the spec's in brief,
// which test/lsp_protocol.py checks against it.
#pragma once

namespace goose {

// The builtin scalar types (spec §3.1): what hover and completion say of
// each.
struct ScalarTypeDoc { const char *name, *summary; };
inline const ScalarTypeDoc *ScalarTypeDocOf(string_view name) {
    static const ScalarTypeDoc docs[] = {
        { "i8",  "8-bit signed integer, two's complement: `-128` to `127`." },
        { "i16", "16-bit signed integer, two's complement: `-32768` to `32767`." },
        { "i32", "32-bit signed integer, two's complement: `-2147483648` to `2147483647`." },
        { "i64", "64-bit signed integer, two's complement: `-9223372036854775808` to `9223372036854775807`.\n\n"
                 "The default integer: what integer literals, `.len` and the builtins produce, and the "
                 "conventional type of indices, sizes and counts." },
        { "u8",  "8-bit unsigned integer: `0` to `255`. A string is `u8` bytes (spec §3.7)." },
        { "u16", "16-bit unsigned integer: `0` to `65535`." },
        { "u32", "32-bit unsigned integer: `0` to `4294967295`." },
        { "u64", "64-bit unsigned integer: `0` to `18446744073709551615`. An integer literal above "
                 "`i64.max` is a `u64`." },
        { "f32", "IEEE 754 single-precision float, 4 bytes. Arithmetic stays 32-bit; an `f32` widens "
                 "to `f64` implicitly, never the reverse. Float literals adapt to it where an `f32` is "
                 "expected." },
        { "f64", "IEEE 754 double-precision float, 8 bytes: the type of a float expression where "
                 "nothing asks for another." },
        { "bool", "`true` or `false`, stored in 1 byte. Produced by comparisons; `if` and `while` "
                  "conditions require it, with no integer-to-bool coercion." },
        { "varint", "Variable-length integer storage type (spec §3.6), allowed only in fields and "
                    "array elements. Reads decode to `i64`; it is writable only at construction." },
    };
    for (auto &d : docs)
        if (name == d.name) return &d;
    return nullptr;
}

inline string ScalarTypeDocText(const ScalarTypeDoc &d) {
    auto text = string(d.summary);
    if (string_view(d.name) != "bool" && string_view(d.name) != "varint")
        Append(text, "\n\nA binary operator's operands reach one common type, its result: a constant "
                     "adapts to the other operand, an operand that widens implicitly (§6.3) takes the "
                     "wider type, and an integer meeting a float takes the float's (§6.1). Anything "
                     "else, such as narrowing, needs `as`.");
    Append(text, "\n\nSpec §3.1, scalars.");
    return text;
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
    if (suffix == "&")
        return "A reference: one machine address, with no pointer arithmetic and no casts, that never "
               "dangles. References are transparent: in a value context it behaves as its pointee, and "
               "`&lvalue` makes one. The compiler checks that it does not outlive its root (spec §9).\n\n"
               "Spec §3.8, references.";
    if (suffix == "?")
        return "An optional: a nullable reference to the type (null is address 0, so it takes no extra "
               "space), with all of a reference's rules; `null` is its empty value. It is not transparent: "
               "narrow it with `if r { ... }`, `guard` or `assert(r)` before use.\n\nSpec §3.8, optionals.";
    if (suffix.substr(0, 2) == "&<")
        return "A relative reference: a reference stored as a narrow offset of the width given instead "
               "of an address, measured from its own field (self-relative) or, with `in pool`, from a "
               "named pool's base. Loading one gives an ordinary reference.\n\nSpec §3.9, relative "
               "references.";
    if (trimmed.empty())
        return "A variable-size array: the length is chosen at construction and stored before the "
               "elements, as a `u32` by default.\n\nSpec §3.3, the array family.";
    if (trimmed == ">..")
        return "A grow-only resizable array: the elements top a data stack, so growing is a bump of "
               "the stack pointer and references into it stay valid as it grows. It stores its length.\n\n"
               "Spec §3.3; the grow rules are §5.1.";
    if (trimmed == ">..<")
        return "A grow-shrink resizable array: as `T[>..]`, the elements top a data stack, and it may "
               "also shrink. It stores its length.\n\nSpec §3.3; the rules are §5.2.";
    if (trimmed == "..")
        return "A capacity array: the capacity is chosen at construction, and it grows and shrinks in "
               "place up to it. It stores its capacity and its length (`u32` by default).\n\n"
               "Spec §3.3; limited arrays are §5.3.";
    if (trimmed.substr(0, 2) == "..")
        return cat("A limited array: capacity `", trimmed.substr(2), "`, fixed at compile time, and it "
                   "grows and shrinks in place up to it, storing only its length in the smallest integer "
                   "type that holds the capacity.\n\nSpec §3.3; limited arrays are §5.3.");
    if (trimmed == ":")
        return "A slice: a reference plus an element count, for a contiguous run of elements inside "
               "some root; the universal parameter type for a range of any array. Made by slicing, "
               "`a[x..y]`. Like a reference, the compiler checks that it does not outlive its root.\n\n"
               "Spec §3.10, slices.";
    if (trimmed == "u8" || trimmed == "u16" || trimmed == "u32" || trimmed == "u64" || trimmed == "varint")
        return cat("A variable-size array whose length is stored as a `", trimmed, "`: the length is "
                   "chosen at construction.\n\nSpec §3.3, the array family.");
    return cat("A fixed-size array of `", trimmed, "` elements: the length is a compile-time constant, "
               "and nothing about it is stored.\n\nSpec §3.3, the array family.");
}

// The text of a documentation file, read again when it changes (by its
// modification time and size), so an edited docs/stdlib.md shows without
// restarting the server.
inline const string &DocFileText(const string &path) {
    struct Cached { std::filesystem::file_time_type time; uintmax_t size = 0; string text; };
    static map<string, Cached> cache;
    std::error_code ec;
    auto time = std::filesystem::last_write_time(path, ec);
    auto size = ec ? 0 : std::filesystem::file_size(path, ec);
    auto &c = cache[path];
    if (ec) {
        c = {};
        return c.text;
    }
    if (c.time == time && c.size == size && !c.text.empty()) return c.text;
    c.time = time;
    c.size = size;
    c.text.clear();
    if (FILE *f = fopen(path.c_str(), "rb")) {
        char buf[65536];
        size_t n;
        while ((n = fread(buf, 1, sizeof buf, f)) > 0) c.text.append(buf, n);
        fclose(f);
    }
    // A file with CRLF line endings (a Windows checkout or editor) reads as LF.
    c.text.erase(std::remove(c.text.begin(), c.text.end(), '\r'), c.text.end());
    return c.text;
}

// The introduction of a module's section in docs/stdlib.md: the text after
// its `## name` heading, up to its first subsection, the next section or
// the first code block, at most two paragraphs. Only for a module of the
// standard library or of a package compiled into the compiler (`gfx`...),
// whose sections docs/stdlib.md has: a program's own module of the same
// name is not that one. The docs are beside the standard library's
// directory, as a release and the source tree have them. Empty for none.
inline string ModuleDocIntro(const Ast &ast, int fileidx, string_view name) {
    if (fileidx < 0 || fileidx >= (int)ast.filepkg.size()) return {};
    auto pkg = ast.filepkg[(size_t)fileidx];
    if (pkg < 0 || pkg >= (int)ast.packages.size()) return {};
    if (!ast.packages[(size_t)pkg].stdlib && ast.packages[(size_t)pkg].builtin < 0) return {};
    for (auto &p : ast.packages) {
        if (!p.stdlib || p.root.empty()) continue;
        auto dir = p.root;
        while (!dir.empty() && (dir.back() == '/' || dir.back() == '\\')) dir.pop_back();
        auto slash = dir.find_last_of("/\\");
        if (slash == string::npos) continue;
        dir.resize(slash);
        auto &text = DocFileText(dir + "/docs/stdlib.md");
        if (text.empty()) continue;
        auto heading = cat("\n## ", name, "\n");
        auto at = text.find(heading);
        if (at == string::npos) return {};
        at += heading.size();
        auto end = text.size();
        for (auto stop : { "\n## ", "\n### ", "\n```" }) end = min(end, text.find(stop, at));
        auto intro = text.substr(at, end - at);
        // At most two paragraphs.
        size_t paras = 0, cut = 0;
        while (paras < 2) {
            auto next = intro.find("\n\n", cut + 1);
            paras++;
            if (next == string::npos) { cut = intro.size(); break; }
            cut = next;
        }
        intro.resize(min(cut, intro.size()));
        while (!intro.empty() && (intro.back() == '\n' || intro.back() == ' ')) intro.pop_back();
        while (!intro.empty() && intro[0] == '\n') intro.erase(0, 1);
        return intro;
    }
    return {};
}

// The comment a file starts with, as text: its `//` lines up to the first
// line that is not one.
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
        // A blank `//` line ends a paragraph; the next line starts the next.
        if (line.empty()) {
            if (!out.empty() && out.substr(out.size() - min<size_t>(2, out.size())) != "\n\n") Append(out, "\n\n");
        } else {
            Append(out, out.empty() || out.back() == '\n' ? "" : " ", line);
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
// to, the module's documentation (its docs/stdlib.md introduction, or the
// comment its file starts with) and what it declares. The range is the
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
        auto slash = imp.path.find_last_of("/\\");
        auto stem = slash == string::npos ? imp.path : imp.path.substr(slash + 1);
        if (stem.size() > 6 && stem.substr(stem.size() - 6) == ".goose") stem.resize(stem.size() - 6);
        auto doc = ModuleDocIntro(*an.ast, f, stem);
        if (doc.empty() && f >= 0) doc = LeadingComment(an.files[(size_t)f].text.text);
        h.doc = doc;
        if (f >= 0)
            if (auto decls = ModuleDeclarations(an, f); !decls.empty())
                Append(h.doc, h.doc.empty() ? "" : "\n\n", decls);
        Append(h.doc, h.doc.empty() ? "" : "\n\n", "`", path, "`");
        if (f < 0) Append(h.doc, " (not analyzed yet)");
        return true;
    }
    return false;
}

// Whether an offset is in a comment (line, or block, which nests) or a
// string or character literal (with `\` escapes, or triple-quoted), by a
// scan of the text from its start, as the lexer reads it.
inline bool InCommentOrLiteral(string_view text, size_t offset) {
    for (size_t i = 0; i < text.size() && i <= offset;) {
        if (text.substr(i, 2) == "//") {
            auto e = text.find('\n', i);
            if (e == string_view::npos || offset < e) return true;
            i = e + 1;
        } else if (text.substr(i, 2) == "/*") {
            auto nesting = 0;
            auto j = i;
            for (; j < text.size(); j++) {
                if (text.substr(j, 2) == "/*") { nesting++; j++; }
                else if (text.substr(j, 2) == "*/") { j++; if (!--nesting) break; }
            }
            if (offset <= j) return true;
            i = j + 1;
        } else if (text.substr(i, 3) == "\"\"\"") {
            auto e = text.find("\"\"\"", i + 3);
            auto close = e == string_view::npos ? text.size() : e + 3;
            if (offset < close) return true;
            i = close;
        } else if (text[i] == '"' || text[i] == '\'') {
            auto q = text[i];
            auto j = i + 1;
            for (; j < text.size() && text[j] != q && text[j] != '\n'; j++)
                if (text[j] == '\\') j++;
            if (offset <= j) return true;
            i = j + 1;
        } else {
            i++;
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
        if (!(ws > 0 && (t[ws - 1] == '.' || t[ws - 1] == ':'))) {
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
