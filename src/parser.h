// Goose compiler — recursive descent parser. One function per grammar construct,
// mirroring the grammar sketch in the spec (Appendix D). The parser builds AST
// nodes and registers top-level symbols; all resolution happens in later phases.
#pragma once

namespace goose {

// An `import a.b.c;` (path a/b/c.goose relative to the importing file's
// package root, §11.1), `import .a.b;` (relative to the importing file), or
// `import name from "source";` (a package: declared by the root file,
// required by any other).
struct Import {
    string path;                     // Slash-separated, no extension.
    bool relative = false;           // Leading dot form.
    string source;                   // The `from` string, "" for none.
    Line line;                       // Of `import`.
    Line end;                        // One past its `;`.
};

// What a token is, where its kind alone does not say, for the formatter
// (format.h): a `<` or `>` of a generic list rather than a comparison, a
// unary operator rather than a binary one, and a bracket whose list may end
// in a comma. Recorded only where Parser::roles is set.
enum TokenRole : uint8_t {
    R_ANGLE_OPEN = 1,     // `<` opening a generic parameter or argument list.
    R_ANGLE_CLOSE = 2,    // `>` closing one; recorded twice for a `>>` closing two.
    R_GLUE = 4,           // `>`, `..` and `<` inside an array type's `[>..<]`.
    R_TYPE_POSTFIX = 8,   // `&`, `?` and `..` after a type.
    R_UNARY = 16,         // A prefix operator, `yield` among them, and `^` in a slice bound.
    R_GLUE_LEFT = 32,     // The `!` of `as!`.
    R_LIST = 64,          // A `(`, `[` or `{` whose list may end in a comma.
    R_FUNVAL = 128,       // The `{` of a trailing block, a function value.
};

struct Parser {
    Ast &ast;
    Lexer lex;
    int fileidx;
    vector<Import> imports;          // Imports encountered, for the driver.

    // The roles of the tokens parsed (TokenRole), by where each starts in
    // the source, for the formatter; null, and nothing recorded, in a
    // compile. A backtrack drops those of what it backtracks over.
    vector<pair<const char *, uint8_t>> *roles = nullptr;
    void Role(uint8_t r) { if (roles) roles->push_back({ lex.attr.data(), r }); }
    void RoleAt(const char *at, uint8_t r) { if (roles) roles->push_back({ at, r }); }
    size_t RoleMark() const { return roles ? roles->size() : 0; }
    void DropRoles(size_t mark) { if (roles) roles->resize(mark); }

    // Rust-style restriction: no struct literals / trailing blocks directly in
    // if/while/for/match/guard scrutinee position, so `if x {` is unambiguous.
    bool no_struct_lit = false;

    // Inside the condition of a `const if` or a `const assert`, where
    // `has_default<`, `same<` and `holds_linear<` begin queries (spec §6.5);
    // elsewhere those names are identifiers.
    bool constcond = false;
    struct CondScope {
        Parser &p;
        bool was;
        CondScope(Parser &_p) : p(_p), was(_p.constcond) { p.constcond = true; }
        ~CondScope() { p.constcond = was; }
    };

    // Statement-level expression state: stmt_level is true only while parsing
    // the spine of a statement expression (cleared inside operands, arguments,
    // and brackets); a block-ended construct there sets stmt_ended, which
    // terminates the statement without a semicolon (the Rust rule) and stops
    // binary/postfix continuation.
    bool stmt_level = false;
    bool stmt_ended = false;

    SFunction *curfn = nullptr;      // The function whose body is being parsed.
    // A for binder's type is followed by the loop's own `in`, so an index
    // type there needs parentheses: `for w: (u32 in nodes) in edges`.
    bool forbindtype = false;

    // Namespaces (spec §11.1): the file's `namespace` directive,
    // and the namespace of the declaration being parsed -- the file's, or the
    // one a qualified declaration name spells -- which every name reference
    // written inside it records as where it resolves first.
    string_view filens;
    string_view curns;
    // The file's namespace aliases, `namespace name = target;`: a reference
    // `name::x` is read as `target::x`, in this file alone.
    unordered_map<string_view, string_view> nsaliases;
    bool declseen = false;           // The directive must come before any declaration.

    // Recovery (docs/implementation.md §2): a statement or a
    // declaration an error is raised in is reported and lost, and the parse
    // goes on after it (ParseBlockBody, ParseTopDecl). A tentative parse
    // (TryParseTyArgs, a function value's parameter prefix) catches the
    // errors of its own extent and backtracks, so nothing is reported or
    // recovered from while one is under way.
    int tentative = 0;
    struct Tentatively {
        Parser &p;
        bool prev;
        Tentatively(Parser &_p) : p(_p), prev(_p.lex.silent) {
            p.tentative++;
            p.lex.silent = true;
        }
        ~Tentatively() {
            p.tentative--;
            p.lex.silent = prev;
        }
    };
    // The incomplete `.` (Dot::incomplete) the statement being parsed holds,
    // if any: kept as a statement of its own where the rest of the
    // statement is lost, so that a completion finds it.
    Dot *pendingdot = nullptr;
    // Recovering from an error has skipped to the end of the file (Resync):
    // the blocks still open there end silently, rather than each report
    // the end once more.
    bool eoferror = false;

    Parser(Ast &_ast, string_view filename, const string &source, int _fileidx)
        : ast(_ast), lex(filename, source, _fileidx), fileidx(_fileidx) {}

    [[noreturn]] void Error(const string &msg) {
        if (tentative) throw CompileError {};
        lex.Error(msg);
    }

    // An error the parse goes on past, reported through the program as the
    // driver and the server read them. A parser's error carries its
    // diagnostic; one without is reported as its text.
    void Report(const CompileError &e) {
        if (e.diags.empty()) {
            Diagnostic d;
            d.message = d.text = e.msg;
            ast.Report(d);
        }
        for (auto &d : e.diags) ast.Report(d);
    }

    // The next token, past any the lexer rejects, each reported once; a
    // token whose scan the error ended is skipped with the rest of its line
    // (Lexer::SkipBrokenToken).
    void NextSkipping() {
        for (;;) {
            try {
                if (lex.scanning) lex.SkipBrokenToken();
                else lex.Next();
                return;
            } catch (CompileError &e) {
                Report(e);
            }
        }
    }

    // Whether the token can only begin a statement (or, at the top level, a
    // declaration), so that a skip finding it at depth 0 stops before it.
    bool StartsNext(bool declaration) {
        switch (lex.tok) {
            case T_LET: case T_VAR: case T_CONST: case T_REUSABLE: case T_RECURSIVE:
            case T_THREADFN: case T_EXTERN: case T_EXPORT: case T_SIMD:
                return true;
            case T_FN: {
                // Not `fn(`, a function type.
                auto next = lex.PeekTok();
                return next == T_IDENT || next == T_COLONCOLON;
            }
            case T_IMPORT: case T_NAMESPACE: case T_STRUCT: case T_ENUM: case T_TYPE:
                return declaration;
            case T_IF: case T_MATCH: case T_LOOP: case T_WHILE: case T_FOR: case T_GUARD:
            case T_DEFER: case T_RETURN: case T_BREAK: case T_CONTINUE:
                return !declaration;
            default:
                return AtFnModifier() || AtPar() || AtReduce();
        }
    }

    // Skips what is left of a statement or declaration an error was raised
    // in, from the token the error is at, `startp` being where it began
    // and, for a statement, `stmtdepth` the braces open before it. A
    // statement is skipped through the next `;` outside the braces opened
    // since the error, or up to and including the `}` that closes the
    // block, which, like a keyword that ends the skip, is where the lexer's
    // count of the braces open (Lexer::DepthBefore) is back at `stmtdepth`:
    // the braces of a struct literal or a match the error is inside are
    // skipped; a declaration through the next `;` at depth 0, or through
    // the `}` matching a `{` at depth 0, its body's. A keyword that can
    // only start the next statement or declaration (StartsNext) ends the
    // skip before it, unless it is the token the failed one began with,
    // which would skip nothing. Returns whether the block ended: its `}`
    // was consumed, or the file ended.
    bool Resync(bool declaration, const char *startp, int stmtdepth = 0) {
        if (lex.scanning) NextSkipping();
        auto depth = 0;  // The braces opened since the error that are open.
        for (auto consumed = lex.attr.data() != startp;; consumed = true) {
            auto atstmt = !declaration && lex.DepthBefore() <= stmtdepth;
            switch (lex.tok) {
                case T_EOF:
                    eoferror = true;
                    return true;
                case T_SEMI:
                    if (depth == 0) {
                        NextSkipping();
                        return false;
                    }
                    break;
                case T_LCURLY:
                    depth++;
                    break;
                case T_RCURLY:
                    if (atstmt) {
                        // The block's own.
                        NextSkipping();
                        return true;
                    }
                    // One closing a brace the statement opened before the
                    // error, or a stray one at the top level, is skipped
                    // like any token.
                    if (depth > 0 && --depth == 0 && declaration) {
                        NextSkipping();
                        return false;
                    }
                    break;
                default:
                    if ((declaration ? depth == 0 : atstmt) && consumed &&
                        StartsNext(declaration))
                        return false;
                    break;
            }
            NextSkipping();
        }
    }

    // Whether the token can only begin a declaration, where a skip through
    // a struct's or enum's body finds it outside the body's own braces: the
    // body lacks its `}`. A field may begin with `let` or `const`.
    bool StartsDeclInBody() {
        switch (lex.tok) {
            case T_LET: case T_CONST: return false;
            default: return StartsNext(true);
        }
    }

    // Skips what is left of the body of a declaration an error was raised
    // in, `depth` being the braces open outside the declaration: through
    // the `}` that closes the body, braces balanced, or up to a keyword
    // only a declaration starts with outside the braces inside the body,
    // where the body lacks its `}`.
    void SkipBody(int depth) {
        while (lex.tok != T_EOF) {
            auto inbody = lex.DepthBefore() == depth + 1;
            if (inbody && lex.tok == T_RCURLY) {
                NextSkipping();
                return;
            }
            if (inbody && StartsDeclInBody()) return;
            NextSkipping();
        }
    }

    // Parses the rest of a declaration whose name stands (`f`), which an
    // error then costs only what had not been parsed: the error is
    // reported, what the member it was raised in made is dropped
    // (Ast::DropSince of `kept`, which `f` moves past each whole member
    // with KeepMember), the declaration is marked `broken`, and the parse
    // skips the rest of it: where `depth`, the braces open before the
    // declaration, is given and the error is inside its body, through the
    // body's `}` (SkipBody), else as Resync skips a declaration, `startp`
    // being where it began.
    template<typename F> void ParseMembers(bool &broken, int depth, const char *startp, F f) {
        auto kept = ast.Mark();
        try {
            f(kept);
        } catch (CompileError &e) {
            if (tentative) throw;
            // As in ParseTopDecl.
            if (!pendingdot) Report(e);
            pendingdot = nullptr;
            ast.DropSince(kept);
            broken = true;
            if (lex.scanning) NextSkipping();
            if (depth >= 0 && lex.DepthBefore() > depth) SkipBody(depth);
            else Resync(true, startp);
        }
    }

    // Moves `kept`, where given, past a whole member (ParseMembers). An
    // incomplete `.` in the member stands with it, and the error of a
    // later member is no consequence of it.
    void KeepMember(Ast::DeclMark *kept) {
        if (!kept) return;
        *kept = ast.Mark();
        pendingdot = nullptr;
    }

    // Where the current token starts.
    Line CurLine() {
        return { lex.tokline, fileidx, (int)(lex.attr.data() - lex.toklinestart) + 1 };
    }
    // One past the token before the current one: where a construct whose
    // last token has been consumed ends.
    Line PrevEnd() {
        return { lex.prevendline, fileidx, (int)(lex.prevend - lex.prevendlinestart) + 1 };
    }
    // A node whose last token has been consumed, or that ends at `end`.
    template<typename T> T *Finish(T *n, Line end) {
        n->end = end;
        return n;
    }
    template<typename T> T *Finish(T *n) { return Finish(n, PrevEnd()); }

    bool IsNext(TType t) {
        if (lex.tok != t) return false;
        lex.Next();
        return true;
    }

    // `inline` is a keyword only before a function declaration (§7.13): it
    // stays a name everywhere else.
    bool AtInline() {
        if (lex.tok != T_IDENT || lex.attr != "inline") return false;
        auto next = lex.PeekTok();
        return next == T_FN || next == T_RECURSIVE || next == T_THREADFN || next == T_IDENT;
    }

    // `pure` likewise, directly before `fn`: a declaration start, so that
    // one on a function with a body is reported for what it is.
    bool AtPure() {
        return lex.tok == T_IDENT && lex.attr == "pure" && lex.PeekTok() == T_FN;
    }

    // `distinct` before a parameter's type (§7.1): a keyword only where a
    // type follows it, as `linear` is.
    bool AtDistinct() {
        if (lex.tok != T_IDENT || lex.attr != "distinct") return false;
        auto next = lex.PeekTok();
        return next == T_IDENT || next == T_CONST || next == T_COLONCOLON || IsPrimTypeToken(next);
    }

    // `par` before `for` or `simd for` (§11.3), a statement start.
    bool AtPar() {
        return lex.tok == T_IDENT && lex.attr == "par" &&
               (lex.PeekTok() == T_FOR || lex.PeekTok() == T_SIMD);
    }

    // `checkfree` and `abortfree` likewise, before the rest of a
    // declaration's modifiers (`inline` among them, which is a name to the
    // lexer).
    bool AtCheckfree() {
        if (lex.tok != T_IDENT || (lex.attr != "checkfree" && lex.attr != "abortfree")) return false;
        auto next = lex.PeekTok();
        return next == T_FN || next == T_RECURSIVE || next == T_THREADFN || next == T_SIMD ||
               next == T_EXTERN || next == T_EXPORT || next == T_IDENT;
    }

    // The tokens after `deprecated` (and its optional message) are a function
    // declaration. The lexer copy lives here, not in AtDeprecated: that one
    // runs at every statement, and a copy in its frame overflows the native
    // stack on a few thousand nested blocks (the formatter's deep-block check).
    bool DeprecatedIntro() {
        auto copy = lex;
        try {
            copy.Next();
            if (copy.tok == T_STRLIT) copy.Next();
        } catch (CompileError &) {
            return false;
        }
        if (copy.tok == T_FN || copy.tok == T_RECURSIVE || copy.tok == T_THREADFN ||
            copy.tok == T_SIMD || copy.tok == T_EXTERN || copy.tok == T_EXPORT)
            return true;
        return copy.tok == T_IDENT && (copy.attr == "inline" || copy.attr == "checkfree" ||
                                       copy.attr == "abortfree" || copy.attr == "trusted" ||
                                       copy.attr == "coro");
    }

    // `deprecated` likewise, first among a declaration's modifiers, with an
    // optional message string before the rest (§7.15). A name everywhere else.
    bool AtDeprecated() {
        if (lex.tok != T_IDENT || lex.attr != "deprecated") return false;
        return DeprecatedIntro();
    }

    // `trusted` likewise (§5.5), before `checkfree` and
    // the rest.
    bool AtTrusted() {
        if (lex.tok != T_IDENT || lex.attr != "trusted") return false;
        auto next = lex.PeekTok();
        return next == T_FN || next == T_RECURSIVE || next == T_THREADFN || next == T_SIMD ||
               next == T_EXTERN || next == T_EXPORT || next == T_IDENT;
    }

    // `coro` likewise, before `fn` (§7.16).
    bool AtCoro() {
        return lex.tok == T_IDENT && lex.attr == "coro" && lex.PeekTok() == T_FN;
    }

    bool AtFnModifier() {
        return AtInline() || AtCheckfree() || AtDeprecated() || AtTrusted() || AtCoro() || AtPure();
    }
    // Whether the code being parsed is in the body of a `coro fn`, where
    // `yield` begins a yield and is a name nowhere else. A function nested
    // in one counts: the checker says that it cannot yield (R7), where a
    // name would only be unknown.
    bool InCoro() const {
        for (auto f = curfn; f; f = f->outer) if (f->iscoro) return true;
        return false;
    }
    bool AtYield() { return lex.tok == T_IDENT && lex.attr == "yield" && InCoro(); }
    // Parsing the value of a `yield`, outside any bracket in it: an `as`
    // there begins the yield's list of answers, not a conversion (§7.16).
    bool yieldvalue = false;
    struct YieldValue {
        Parser &p;
        bool was;
        YieldValue(Parser &_p, bool on) : p(_p), was(_p.yieldvalue) { p.yieldvalue = on; }
        ~YieldValue() { p.yieldvalue = was; }
    };

    // `linear` is a keyword only where a type begins and another type follows
    // it, which no type name is followed by: it stays a name everywhere else.
    bool AtLinear() {
        if (lex.tok != T_IDENT || lex.attr != "linear") return false;
        auto next = lex.PeekTok();
        return next == T_IDENT || next == T_CONST || next == T_COLONCOLON ||
               next == T_LPAREN || IsPrimTypeToken(next);
    }

    // `reduce` is a keyword only directly before `var` (or before `let` or
    // `const`, which ParseVarDecl then rejects): a name everywhere else.
    bool AtReduce() {
        if (lex.tok != T_IDENT || lex.attr != "reduce") return false;
        auto next = lex.PeekTok();
        return next == T_VAR || next == T_LET || next == T_CONST;
    }

    // `cap Name;` / `cap ns::Name;` at top level. A name everywhere
    // else; the lookahead requires the semicolon right after the name.
    bool AtCapDecl() {
        if (lex.tok != T_IDENT || lex.attr != "cap") return false;
        auto copy = lex;
        try {
            copy.Next();
            if (copy.tok == T_COLONCOLON) {
                copy.Next();
                if (copy.tok != T_IDENT) return false;
                copy.Next();
            } else {
                if (copy.tok != T_IDENT) return false;
                copy.Next();
                if (copy.tok == T_COLONCOLON) {
                    copy.Next();
                    if (copy.tok != T_IDENT) return false;
                    copy.Next();
                }
            }
        } catch (CompileError &) {
            return false;
        }
        return copy.tok == T_SEMI;
    }

    // `uses { Cap, ... }` after a function's result list.
    bool AtUses() {
        return lex.tok == T_IDENT && lex.attr == "uses" && lex.PeekTok() == T_LCURLY;
    }
    bool AtProvide() {
        return lex.tok == T_IDENT && lex.attr == "provide" && lex.PeekTok() == T_LCURLY;
    }
    void ParseUsesClause(SFunction *sf) {
        lex.Next();
        Expect(T_LCURLY, "uses clause");
        while (lex.tok != T_RCURLY) {
            CapUse u;
            u.line = CurLine();
            u.name = ParseQualifiedName("uses clause");
            sf->caps.push_back(u);
            if (!IsNext(T_COMMA)) break;
        }
        Expect(T_RCURLY, "uses clause");
    }
    void ParseProvideClause(SFunction *sf) {
        lex.Next();
        Expect(T_LCURLY, "provide clause");
        while (lex.tok != T_RCURLY) {
            CapProvide p;
            p.line = CurLine();
            p.cap = ParseQualifiedName("provide clause");
            Expect(T_ASSIGN, "provide clause");
            p.impl = ParseQualifiedName("provide clause");
            sf->provides.push_back(p);
            if (!IsNext(T_COMMA)) break;
        }
        Expect(T_RCURLY, "provide clause");
    }

    void Expect(TType t, const char *context) {
        if (lex.tok != t)
            Error(cat("expected \'", TName(t), "\' in ", context, ", found \'", TokStr(), "\'"));
        lex.Next();
    }

    string TokStr() {
        switch (lex.tok) {
            case T_IDENT: case T_INTLIT: case T_FLTLIT: return string(lex.attr);
            case T_STRLIT: return "string literal";
            default: return TName(lex.tok);
        }
    }

    string_view ExpectIdent(const char *context) {
        if (lex.tok != T_IDENT)
            Error(cat("expected identifier in ", context, ", found \'", TokStr(), "\'"));
        auto name = lex.attr;
        lex.Next();
        return name;
    }

    // A `>` that may be the first half of a `>>` closing two nested generic lists.
    void ExpectClosingAngle(const char *context) {
        if (lex.tok == T_SHR || lex.tok == T_GT) Role(R_ANGLE_CLOSE);
        if (lex.tok == T_SHR) { lex.tok = T_GT; return; }
        Expect(T_GT, context);
    }

    template<typename T, typename... Args> T *New(Args &&...args) {
        return ast.New<T>(std::forward<Args>(args)...);
    }

    TypeExpr *NewUnresolvedType(string_view name, Line line) {
        auto t = ast.NewType(TY_UNRESOLVED, line);
        t->named = ast.NewDetail<TypeName>();
        t->named->name = name;
        t->named->ns = curns;
        return t;
    }

    // A reference to a declaration: `name`, `ns::name`, or `::name`. The
    // qualified spellings are interned as one string (Ident::name).
    // A qualifier that is one of the file's aliases is replaced by its
    // target, so nothing past the parser sees the alias. `written`, where
    // given, is set to the source text of the name, for diagnostics.
    string_view ParseQualifiedName(const char *context, string_view *written = nullptr) {
        auto start = lex.attr.data();
        auto spelled = [&](string_view leaf) {
            if (written) *written = string_view(start, (size_t)(leaf.data() + leaf.size() - start));
        };
        if (IsNext(T_COLONCOLON)) {
            auto leaf = ExpectIdent(context);
            spelled(leaf);
            return ast.Intern(cat("::", leaf));
        }
        auto name = ExpectIdent(context);
        spelled(name);
        if (!IsNext(T_COLONCOLON)) return name;
        if (auto it = nsaliases.find(name); it != nsaliases.end()) name = it->second;
        auto leaf = ExpectIdent(context);
        spelled(leaf);
        return ast.Intern(cat(name, "::", leaf));
    }

    string_view ParseStorageName(const char *context) {
        auto name = ParseQualifiedName(context);
        while (IsNext(T_DOT)) name = ast.Intern(cat(name, ".", ExpectIdent(context)));
        return name;
    }

    // A top-level declaration's name: `name` in the file's namespace, or
    // `ns::name` / `::name` placing it in that namespace instead, which is
    // how a dump carries every file's namespace in one file. The rest of
    // the declaration is then parsed as written in that namespace.
    string_view ParseDeclName(const char *context) {
        if (lex.tok == T_IDENT && lex.PeekTok() == T_COLONCOLON)
            if (auto it = nsaliases.find(lex.attr); it != nsaliases.end())
                Error(cat("a declaration names its namespace, not an alias: ", lex.attr,
                          " is an alias of ", it->second));
        auto name = lex.tok == T_COLONCOLON ? string_view {} : ExpectIdent(context);
        if (IsNext(T_COLONCOLON)) {
            curns = name;
            name = ExpectIdent(context);
        }
        return name;
    }

    string QualifiedStr(string_view ns, string_view name) {
        return ns.empty() ? string(name) : cat(ns, "::", name);
    }

    // ------------------------------------------------------------------
    // Top level.

    void ParseTop() {
        while (lex.tok != T_EOF) ParseTopDecl();
    }

    // A declaration an error is raised in is reported and dropped, whatever
    // it made so far with it, and the parse goes on at the next one
    // (Resync). A function whose body lost a statement is no such error:
    // its body recovered (ParseBlockBody), and the function stands, marked
    // broken; nor is one past the name of a struct, an enum or a function,
    // which stands with what was parsed before the error (ParseMembers).
    void ParseTopDecl() {
        ast.CheckCancel();
        auto mark = ast.Mark();
        auto startp = lex.attr.data();
        pendingdot = nullptr;
        try {
            ParseTopDeclInner();
        } catch (CompileError &e) {
            if (tentative) throw;
            // An incomplete `.` was reported already; the error that
            // followed it is a consequence.
            if (!pendingdot) Report(e);
            pendingdot = nullptr;
            ast.DropSince(mark);
            Resync(true, startp);
        }
    }

    void ParseTopDeclInner() {
        auto line = CurLine();
        auto doc = lex.doc;
        curns = filens;
        switch (lex.tok) {
            case T_NAMESPACE: {
                // `namespace name;`: at most once, ahead of the declarations
                // (imports may come either side of it). `namespace name =
                // target;` is an alias instead, also ahead of them, so it is
                // in place before any reference it rewrites.
                lex.Next();
                if (lex.tok == T_IDENT && lex.PeekTok() == T_ASSIGN) {
                    // Each check runs while its name is the current token,
                    // which is where the error is placed. One that comes
                    // too late is still an alias, reported and kept, so
                    // that each use of it is not an error of its own.
                    if (declseen)
                        ast.Report(lex.Diagnose("a namespace alias must precede all declarations",
                                                lex.tokline, lex.toklinestart));
                    auto name = lex.attr;
                    if (nsaliases.count(name)) Error(cat("namespace alias ", name, " declared twice in this file"));
                    if (name == filens) Error(cat("namespace alias ", name, " is this file's own namespace"));
                    lex.Next();
                    Expect(T_ASSIGN, "namespace alias");
                    if (lex.tok == T_IDENT) {
                        if (lex.attr == name) Error(cat("namespace alias ", name, " names itself"));
                        if (auto it = nsaliases.find(lex.attr); it != nsaliases.end())
                            Error(cat("a namespace alias names a namespace, not an alias: ", lex.attr,
                                      " is an alias of ", it->second));
                    }
                    auto targetline = CurLine();
                    auto target = ExpectIdent("namespace alias");
                    Expect(T_SEMI, "namespace alias");
                    nsaliases[name] = target;
                    ast.nsaliases.push_back({ fileidx, name, target, targetline });
                    return;
                }
                if (!filens.empty()) Error("namespace declared twice in this file");
                if (declseen) Error("the namespace declaration must precede all declarations");
                if (lex.tok == T_IDENT && nsaliases.count(lex.attr))
                    Error(cat("namespace ", lex.attr, " is an alias in this file"));
                filens = ExpectIdent("namespace declaration");
                Expect(T_SEMI, "namespace declaration");
                // The namespace exists from here, declarations or not, so an
                // alias in another file may name it.
                ast.NS(filens);
                curns = filens;
                return;
            }
            case T_IMPORT: {
                Import imp;
                imp.line = line;
                lex.Next();
                imp.relative = IsNext(T_DOT);
                imp.path = ExpectIdent("import");
                while (IsNext(T_DOT)) Append(imp.path, "/", ExpectIdent("import"));
                // `from` is an identifier here, as in `return x from f`.
                if (lex.tok == T_IDENT && lex.attr == "from") {
                    if (imp.relative || imp.path.find('/') != string::npos)
                        Error("a sourced import names one package: import name from \"source\";");
                    lex.Next();
                    if (lex.tok != T_STRLIT) Error("expected the package's source, a string, after from");
                    if (lex.sval.empty()) Error("a package source is a path or a git repository");
                    if (lex.sval.find('\0') != string::npos) Error("NUL character in package source");
                    imp.source = lex.sval;
                    lex.Next();
                }
                Expect(T_SEMI, "import");
                imp.end = PrevEnd();
                // Not a topdecl: the driver inlines the imported file's decls,
                // which keeps a dump of the program self-contained.
                imports.push_back(imp);
                return;
            }
            default: break;
        }
        declseen = true;
        // `cap Name;` declares a compile-time capability tag.
        if (AtCapDecl()) {
            lex.Next();
            auto nameline = CurLine();
            auto name = ParseDeclName("capability declaration");
            auto ns = curns;
            auto qname = ast.QualifiedName(ns, name);
            auto &cm = ast.NS(ns).capmap;
            if (cm.count(name)) {
                // Report at the duplicate's name token, then keep only the
                // first declaration. Consume the semicolon so parsing goes on.
                Diagnostic d;
                d.where = LocOf(nameline);
                d.message = cat("capability already declared: ", qname);
                ast.Report(std::move(d));
                Expect(T_SEMI, "capability declaration");
                return;
            }
            auto c = new SCap();
            c->name = name;
            c->ns = ns;
            c->qname = qname;
            c->line = line;
            c->doc = doc;
            Expect(T_SEMI, "capability declaration");
            c->end = PrevEnd();
            ast.capdecls.push_back(c);
            cm[name] = c;
            ast.topdecls.push_back(Finish(New<CapDecl>(line, c)));
            return;
        }
        // Contextual: a variable, field or function named root remains a name.
        if (lex.tok == T_IDENT && lex.attr == "root" && lex.PeekTok() == T_STRUCT) {
            ParseStructDecl(true);
            return;
        }
        if (AtFnModifier()) goto fndecl;
        if (AtReduce()) ParseVarDecl(true);   // Rejected there: a global is never a reduction.
        switch (lex.tok) {
            case T_STRUCT: ParseStructDecl(); return;
            case T_ENUM:   ParseEnumDecl();   return;
            case T_TYPE: {
                lex.Next();
                auto al = new SAlias();
                ast.aliases.push_back(al);
                al->name = ParseDeclName("type alias");
                al->ns = curns;
                al->qname = ast.QualifiedName(al->ns, al->name);
                al->line = line;
                al->doc = doc;
                CheckFreshTypeName(al->ns, al->name);
                Expect(T_ASSIGN, "type alias");
                al->type = ParseType();
                if (lex.tok == T_IDENT && lex.attr == "where") {
                    lex.Next();
                    // The predicate is a compile-time expression over `self`
                    // (refinements.h). Give the alias its own type node so attaching
                    // the refinement below never mutates a shared primitive.
                    auto nt = ast.NewType(al->type->kind, al->type->line);
                    *nt = *al->type;
                    al->type = nt;
                    al->where = ParseExpr();
                }
                Expect(T_SEMI, "type alias");
                al->end = PrevEnd();
                ast.NS(al->ns).aliasmap[al->name] = al;
                ast.topdecls.push_back(Finish(New<AliasDecl>(line, al)));
                return;
            }
            case T_EXTERN: {
                // `extern "lib" {` opens a block of declarations bound from
                // a shared library (§7.10), which the string alone does not
                // tell from a declaration's symbol: the parse reads past it
                // and hands the declaration what it consumed.
                ExternPrefix pre { CurLine(), lex.doc, "", "" };
                auto depth = lex.DepthBefore();
                auto startp = lex.attr.data();
                lex.Next();
                if (lex.tok == T_STRLIT) {
                    pre.cname = lex.sval;
                    lex.Next();
                }
                if (lex.tok == T_LCURLY) {
                    ParseExternBlock(pre.cname, depth, startp);
                    return;
                }
                ast.topdecls.push_back(ParseFnDecl(false, &pre));
                return;
            }
            case T_RECURSIVE: case T_FN: case T_THREADFN: case T_EXPORT:
            case T_SIMD: fndecl: {
                auto fd = ParseFnDecl(false);
                ast.topdecls.push_back(fd);
                return;
            }
            case T_REUSABLE: case T_LET: case T_VAR: case T_CONST: {
                auto vd = ParseVarDecl(true);
                Expect(T_SEMI, "global declaration");
                ast.topdecls.push_back(vd);
                return;
            }
            default:
                Error(cat("top-level declaration expected, found \'", TokStr(), "\'"));
        }
    }

    void CheckFreshTypeName(string_view ns, string_view name) {
        if (auto n = ast.FindNS(ns); n && n->TypeNameExists(name))
            Error(cat("type name already declared: ", QualifiedStr(ns, name)));
    }

    // `kept`, where given, is moved past each whole parameter (ParseMembers).
    void ParseGenerics(vector<GenericParam> &generics, Ast::DeclMark *kept = nullptr,
                       bool allow_integer = false) {
        if (lex.tok != T_LT) return;
        Role(R_ANGLE_OPEN);
        lex.Next();
        for (;;) {
            GenericParam g;
            if (IsNext(T_TI64)) {
                if (!allow_integer) Error("integer generic parameters are supported only on ordinary functions");
                g.integer = true;
            }
            g.line = CurLine();
            g.name = ExpectIdent("generic parameter list");
            for (auto &prev : generics)
                if (prev.name == g.name) Error(cat("duplicate type parameter name: ", g.name));
            if (IsNext(T_COLON)) {
                if (g.integer) Error("an integer generic parameter takes no type bound");
                g.bound = ParseType();
            }
            generics.push_back(g);
            KeepMember(kept);
            if (!IsNext(T_COMMA)) break;
            if (lex.tok == T_GT || lex.tok == T_SHR) break;
        }
        ExpectClosingAngle("generic parameter list");
    }

    // A declaration's type parameters have lexical priority over every
    // namespace (§11.1). Mark their uses before whole-program name resolution
    // can mistake them for an unrelated struct, enum or alias. Do this after
    // parsing the declaration so bounds can also name later parameters, and
    // include nested functions, which inherit the enclosing type parameters.
    void BindGenericNames(size_t firsttype, const vector<GenericParam> &generics) {
        for (auto i = firsttype; i < ast.alltypes.size(); i++) {
            auto t = ast.alltypes[i];
            if (t->kind == TY_ARRAY && t->arr->sizeexpr) {
                if (auto id = Is<Ident>(t->arr->sizeexpr); id && !id->extentmatched) {
                    for (auto &g : generics) if (id->name == g.name) {
                        id->extentmatched = true;
                        id->generic_extent = g.integer;
                        if (g.integer) t->arr->sizeparam = g.name;
                        break;
                    }
                }
            }
            if (t->kind != TY_UNRESOLVED) continue;
            for (auto &g : generics)
                if (t->named->name == g.name) {
                    t->kind = TY_GENERIC;
                    t->named->integerparam = g.integer;
                    break;
                }
        }
    }

    void ParseStructDecl(bool isroot = false) {
        auto firsttype = ast.alltypes.size();
        auto line = CurLine();
        auto doc = lex.doc;
        auto depth = lex.DepthBefore();
        auto startp = lex.attr.data();
        if (isroot) lex.Next();
        Expect(T_STRUCT, "struct declaration");
        auto st = new SStruct();
        st->isroot = isroot;
        ast.structs.push_back(st);
        st->name = ParseDeclName("struct declaration");
        st->ns = curns;
        st->qname = ast.QualifiedName(st->ns, st->name);
        st->line = line;
        st->doc = doc;
        CheckFreshTypeName(st->ns, st->name);
        ParseMembers(st->broken, depth, startp, [&](Ast::DeclMark &kept) {
            ParseGenerics(st->generics, &kept);
            if (lex.tok == T_LCURLY) Role(R_LIST);
            Expect(T_LCURLY, "struct declaration");
            ParseFieldList(st->fields, "struct body", &kept);
            Expect(T_RCURLY, "struct declaration");
        });
        st->end = PrevEnd();
        BindGenericNames(firsttype, st->generics);
        ast.NS(st->ns).structmap[st->name] = st;
        ast.topdecls.push_back(Finish(New<StructDecl>(line, st)));
    }

    // `kept`, where given, is moved past each whole field (ParseMembers).
    void ParseFieldList(vector<Field> &fields, const char *context,
                        Ast::DeclMark *kept = nullptr) {
        while (lex.tok != T_RCURLY) {
            Field f;
            f.line = CurLine();
            f.doc = lex.doc;
            if (IsNext(T_PAD)) {
                f.ispad = true;
                if (lex.tok == T_INTLIT) {
                    if (lex.iuns || lex.ival > MAX_VALUE_SIZE)
                        Error("padding exceeds the 2^48 byte limit (§10.4)");
                    f.padsize = lex.ival;
                    lex.Next();
                }
            } else {
                // `const f: T` is `let f: const T` (§3.2).
                auto constq = IsNext(T_CONST);
                f.isconst = constq || IsNext(T_LET);
                f.line = CurLine();
                f.name = ExpectIdent(context);
                for (auto &prev : fields)
                    if (!prev.ispad && prev.name == f.name)
                        Error(cat("duplicate field name: ", f.name));
                Expect(T_COLON, context);
                f.type = ParseType();
                if (constq) f.type = ast.ConstOf(f.type);
                if (IsNext(T_ASSIGN)) f.defaultval = ParseExpr();
            }
            fields.push_back(f);
            KeepMember(kept);
            if (!IsNext(T_COMMA)) break;
        }
    }

    void ParseEnumDecl() {
        auto firsttype = ast.alltypes.size();
        auto line = CurLine();
        auto doc = lex.doc;
        auto depth = lex.DepthBefore();
        auto startp = lex.attr.data();
        lex.Next();
        auto en = new SEnum();
        ast.enums.push_back(en);
        en->name = ParseDeclName("enum declaration");
        en->ns = curns;
        en->qname = ast.QualifiedName(en->ns, en->name);
        en->line = line;
        en->doc = doc;
        CheckFreshTypeName(en->ns, en->name);
        ParseMembers(en->broken, depth, startp, [&](Ast::DeclMark &kept) {
            ParseGenerics(en->generics, &kept);
            if (lex.tok == T_LCURLY) Role(R_LIST);
            Expect(T_LCURLY, "enum declaration");
            while (lex.tok != T_RCURLY) {
                SVariant v;
                v.line = CurLine();
                v.doc = lex.doc;
                v.name = ExpectIdent("enum variant");
                for (auto &prev : en->variants)
                    if (prev.name == v.name) Error(cat("duplicate variant name: ", v.name));
                if (lex.tok == T_LCURLY) {
                    Role(R_LIST);
                    lex.Next();
                    v.has_payload = true;
                    ParseFieldList(v.fields, "variant body");
                    Expect(T_RCURLY, "enum variant");
                }
                en->variants.push_back(v);
                KeepMember(&kept);
                if (!IsNext(T_COMMA)) break;
            }
            Expect(T_RCURLY, "enum declaration");
        });
        en->end = PrevEnd();
        BindGenericNames(firsttype, en->generics);
        ast.NS(en->ns).enummap[en->name] = en;
        ast.topdecls.push_back(Finish(New<EnumDecl>(line, en)));
    }

    bool InFetchedPackage() const {
        return ast.FetchedOrBuiltinFile(fileidx);
    }

    // An `extern` a caller consumed before ParseFnDecl, with its string: a
    // declaration's own in the deprecated spelling (ParseTopDecl), or the
    // library of the extern block the declaration is a member of
    // (ParseExternBlock), where the member is written without `extern`.
    struct ExternPrefix {
        Line line;
        string_view doc;    // The documentation above the declaration (Lexer::doc).
        string cname;       // The deprecated `extern "sym" fn`'s symbol, or empty.
        string dylib;       // The block's library; empty outside a block.
    };

    // `extern "lib" { ... }` (§7.10): declarations bound from the shared
    // library `lib` as the program starts. Each member is an extern fn with
    // the block's library and goes into topdecls as the declaration it is;
    // the dump prints the block back around the run of them (Ast::Dump).
    // An error in a member loses that member, and the parse goes on at the
    // next member a skip of the rest finds (SkipBody), or past the block.
    void ParseExternBlock(const string &lib, int depth, const char *startp) {
        if (lib.empty()) Error("an extern block names the library it binds from: extern \"lib\" {");
        Expect(T_LCURLY, "extern block");
        auto broken = false;
        while (lex.DepthBefore() > depth && lex.tok != T_RCURLY && lex.tok != T_EOF) {
            curns = filens;
            ExternPrefix pre { CurLine(), lex.doc, "", lib };
            auto memberp = lex.attr.data();
            ParseMembers(broken, depth, startp, [&](Ast::DeclMark &kept) {
                ast.topdecls.push_back(ParseFnDecl(false, &pre));
                kept = ast.Mark();
            });
            // The skip stops before a keyword only a declaration starts
            // with, which may be the one the lost member failed at (an
            // `extern` of its own, say): past it, or the error repeats.
            if (lex.attr.data() == memberp) NextSkipping();
        }
        // The completed members already stand in the namespace. Keep them
        // through a missing closing brace or a lexer error just past it.
        if (lex.DepthBefore() > depth)
            ParseMembers(broken, depth, startp, [&](Ast::DeclMark &) {
                Expect(T_RCURLY, "extern block");
            });
    }

    FnDecl *ParseFnDecl(bool nested, const ExternPrefix *pre = nullptr) {
        auto firsttype = ast.alltypes.size();
        auto line = pre ? pre->line : CurLine();
        auto startp = lex.attr.data();
        auto sf = new SFunction();
        ast.functions.push_back(sf);
        sf->line = line;
        sf->doc = pre ? pre->doc : lex.doc;
        sf->isnested = nested;
        sf->outer = curfn;
        auto inblock = pre && !pre->dylib.empty();
        if (pre) {
            sf->isextern = true;
            sf->cname = pre->cname;
            sf->dylib = pre->dylib;
            if (inblock && lex.tok == T_STRLIT)
                Error(cat("a member's symbol follows its signature: fn name(...) = \"", lex.sval,
                          "\"; (§7.10)"));
        }
        // `extern "sym" fn`, the symbol before the signature: deprecated
        // for the `= "sym"` after it, and warned of once the name is known.
        auto oldcname = pre && !inblock && !pre->cname.empty();
        auto oldline = line;
        if (AtDeprecated()) {
            sf->isdeprecated = true;
            lex.Next();
            if (lex.tok == T_STRLIT) {
                sf->deprecatemsg = lex.sval;
                lex.Next();
            }
        }
        string_view claim;   // `checkfree` or `abortfree`.
        auto quals = [&]() {
            while (AtCheckfree() || AtTrusted()) {
                if (AtCheckfree()) {
                    if (claim == lex.attr) Error(cat(claim, " repeated in a function declaration"));
                    if (!claim.empty())
                        Error("abortfree says that no bounds check is left as well: checkfree is "
                              "not written beside it");
                    claim = lex.attr;
                } else {
                    if (sf->trusted) Error("trusted repeated in a function declaration");
                    sf->trusted = true;
                }
                lex.Next();
            }
        };
        quals();
        if (lex.tok == T_EXPORT) {
            if (sf->isextern) Error("export fn cannot be extern");
            sf->isexport = true;
            if (nested) Error("export fn must be declared at top level");
            lex.Next();
            if (lex.tok == T_STRLIT) {
                sf->cname = lex.sval;
                lex.Next();
            }
        }
        if (lex.tok == T_EXTERN) {
            if (sf->isexport) Error("export fn cannot be extern");
            if (inblock)
                Error("a declaration in an extern block is written without extern: the block's "
                      "extern covers it");
            if (sf->isextern) Error("extern repeated in a function declaration");
            sf->isextern = true;
            if (nested) Error("extern fn must be declared at top level");
            oldline = CurLine();
            lex.Next();
            if (lex.tok == T_STRLIT) {
                sf->cname = lex.sval;
                oldcname = true;
                lex.Next();
            }
        }
        quals();
        if (!claim.empty() && sf->isextern)
            Error(cat("extern fn cannot be ", claim, ": it has no body to check"));
        if (sf->trusted && sf->isextern)
            Error("extern fn cannot be trusted: its linear parameters and results are C's to "
                  "account for already");
        // A nested function is part of the body it is declared in.
        sf->checkfree = !claim.empty() || (nested && curfn && curfn->checkfree);
        sf->abortfree = claim == "abortfree" || (nested && curfn && curfn->abortfree);
        if (IsNext(T_SIMD)) {
            if (sf->isextern) Error("extern fn cannot be simd: it has no body to compile");
            sf->issimd = true;
        }
        if (AtInline()) {
            if (sf->isextern) Error("extern fn cannot be inline: it has no body to copy");
            if (sf->isexport) Error("export fn cannot be inline: its C wrapper calls it");
            if (sf->issimd) Error("simd fn cannot be inline: its callers would run the baseline only");
            sf->isinline = true;
            lex.Next();
        }
        sf->isrec = IsNext(T_RECURSIVE);
        if (sf->isinline && sf->isrec) Error("recursive fn cannot be inline");
        if (AtCoro()) {
            // A coroutine's frame is sized by its whole call tree, which a
            // recursion would leave without a bound (§7.16).
            if (sf->isrec) Error("coro fn cannot be recursive: its frame holds its whole call tree");
            if (sf->isextern) Error("extern fn cannot be a coro fn: it has no body to suspend");
            if (sf->isexport) Error("export fn cannot be a coro fn: C has no frame to resume it with");
            if (sf->isinline) Error("coro fn cannot be inline: what a resume runs is its body already");
            if (sf->issimd) Error("coro fn cannot be simd");
            if (sf->trusted) Error("coro fn cannot be trusted");
            if (nested) Error("coro fn must be declared at top level");
            sf->iscoro = true;
            lex.Next();
        }
        // Contextual: `pure` is a name anywhere but directly before an
        // extern's `fn`.
        if (lex.tok == T_IDENT && lex.attr == "pure" && lex.PeekTok() == T_FN) {
            if (!sf->isextern)
                Error("pure is for extern fn declarations: a Goose function's effects are "
                      "inferred from its body (§7.10)");
            sf->ispure = true;
            lex.Next();
        }
        if (lex.tok == T_THREADFN) {
            if (sf->isinline) Error("thread_fn cannot be inline");
            sf->isthread = true;
            if (nested) Error("thread_fn must be declared at top level");
            lex.Next();
        } else {
            Expect(T_FN, "function declaration");
        }
        if (nested) {
            sf->name = ExpectIdent("function declaration");
            if (lex.tok == T_COLONCOLON)
                Error("a nested function cannot be declared into a namespace");
        } else {
            sf->name = ParseDeclName("function declaration");
        }
        sf->ns = curns;
        sf->qname = ast.QualifiedName(sf->ns, sf->name);
        // A coroutine's name is its frame's type as well (DeclareFrame).
        if (sf->iscoro)
            if (auto n = ast.FindNS(sf->ns); n && n->TypeNameExists(sf->name)) {
                auto other = n->structmap.find(sf->name);
                Error(other != n->structmap.end() && other->second->coro
                          ? cat("coro fn ", QualifiedStr(sf->ns, sf->name), " is already "
                                "declared: a coroutine's name is its frame's type, so it has no "
                                "overloads")
                          : cat("coro fn ", QualifiedStr(sf->ns, sf->name), " declares a type "
                                "of its name, its frame, and that type name is already declared"));
            }
        // A top-level function's header recovers from its errors: the
        // function stands, with no body (SFunction::brokensig). A nested one
        // is lost with the statement it is, as the block recovers.
        auto header = [&](Ast::DeclMark *kept) {
            ParseGenerics(sf->generics, kept,
                          !sf->iscoro && !sf->isextern && !sf->isexport && !sf->isthread);
            if (lex.tok == T_LPAREN) Role(R_LIST);
            Expect(T_LPAREN, "function declaration");
            while (lex.tok != T_RPAREN) {
                Param p;
                p.isvar = IsNext(T_VAR);
                p.line = CurLine();
                p.name = ExpectIdent("parameter list");
                for (auto &g : sf->generics)
                    if (g.integer && g.name == p.name)
                        Error(cat("parameter ", p.name, " shadows an integer generic parameter"));
                for (auto &prev : sf->params)
                    if (prev.name == p.name) Error(cat("duplicate parameter name: ", p.name));
                if (IsNext(T_COLON)) {
                    p.isdistinct = AtDistinct();
                    if (p.isdistinct) lex.Next();
                    p.type = ParseType();
                }
                if (sf->iscoro && !p.type)
                    Error(cat("coro fn parameter ", p.name, " needs a type: the parameters are "
                              "the fields of the coroutine's frame"));
                if (IsNext(T_ASSIGN)) {
                    // A default is a value of the parameter's type (§7.1), which
                    // an untyped parameter has only from an argument.
                    if (!p.type)
                        Error(cat("parameter ", p.name, " has a default but no type: an untyped "
                                  "parameter takes its type from its argument (§7.1)"));
                    if (sf->isthread)
                        Error(cat("thread_fn parameter ", p.name, " cannot have a default: "
                                  "thread_spawn passes every argument (§11.2)"));
                    p.defaultval = ParseExpr();
                } else if (!sf->params.empty() && sf->params.back().defaultval) {
                    Error(cat("parameter ", p.name, " needs a default: only trailing parameters "
                              "have defaults, and ", sf->params.back().name,
                              " before it has one (§7.1)"));
                }
                sf->params.push_back(p);
                KeepMember(kept);
                if (!IsNext(T_COMMA)) break;
            }
            Expect(T_RPAREN, "function declaration");
            if (IsNext(T_ARROW)) {
                // Declaration headers take a bare comma-separated return type list.
                sf->has_rets = true;
                for (;;) {
                    auto name = ParseResultName(sf);
                    sf->rets.push_back(ParseType());
                    sf->retnames.push_back(name);
                    KeepMember(kept);
                    if (!IsNext(T_COMMA)) break;
                }
            }
            if (sf->iscoro) {
                // `yield Y`: what each yield hands the resumer. `resume X`:
                // what each resume passes, the value of a yield (§7.16).
                if (lex.tok == T_IDENT && lex.attr == "yield") {
                    lex.Next();
                    sf->yieldtype = ParseType();
                    KeepMember(kept);
                }
                if (lex.tok == T_IDENT && lex.attr == "resume") {
                    lex.Next();
                    sf->resumetype = ParseType();
                    KeepMember(kept);
                }
                if (lex.tok == T_IDENT && lex.attr == "yield")
                    Error("a coro fn's yield type is written before its resume type");
            }
            // `uses { ... }` and `provide { Cap = Impl }` clauses.
            {
                auto seenuses = false, seenprovide = false;
                while (AtUses() || AtProvide()) {
                    if (AtUses()) {
                        if (seenuses) Error("a function has one uses clause");
                        seenuses = true;
                        ParseUsesClause(sf);
                    } else {
                        if (seenprovide) Error("a function has one provide clause");
                        if (sf->isextern)
                            Error("extern fn cannot have a provide clause: it has no body to scope it");
                        seenprovide = true;
                        ParseProvideClause(sf);
                    }
                    KeepMember(kept);
                }
            }
            if (AtRequires()) {
                sf->clause = ParseClause(sf, false);
                KeepMember(kept);
            }
            if (AtEnsures()) {
                sf->promise = ParseClause(sf, true);
                if (AtRequires())
                    Error("a function's requires clause is written before its ensures clause (§7.18)");
                KeepMember(kept);
            }
            if (sf->isextern) {
                // The symbol where a body would go: `fn delay(ms: u32) = "SDL_Delay";`.
                if (IsNext(T_ASSIGN)) {
                    if (lex.tok != T_STRLIT)
                        Error("an extern fn's symbol is a string: fn name(...) = \"symbol\"; (§7.10)");
                    if (oldcname)
                        Error(cat("extern fn ", sf->name, " names its symbol twice, as \"", sf->cname,
                                  "\" and \"", lex.sval, "\": write only = \"", lex.sval, "\""));
                    sf->cname = lex.sval;
                    lex.Next();
                } else if (oldcname && !InFetchedPackage()) {
                    ast.Warn(LocOf(oldline),
                             cat("extern \"", sf->cname, "\" fn is deprecated: write the symbol after "
                                 "the signature, extern fn ", sf->name, "(...) = \"", sf->cname,
                                 "\"; (§7.10)"));
                }
                if (sf->cname.empty()) sf->cname = string(sf->name);
                // The runtime entry points that read every stack top through
                // the registry rather than through their arguments.
                sf->readsalltops = sf->cname == "gs_trim_memory";
                sf->takesloc = sf->cname == "gs_slice_pool_place" ||
                               sf->cname == "gs_slice_pool_free" ||
                               sf->cname == "gs_slice_pool_regrow" ||
                               sf->cname == "gs_slice_pool_trim";
                Expect(T_SEMI, "extern declaration");
            } else if (lex.tok == T_ASSIGN) {
                Error("only an extern fn takes a symbol after its signature: = \"symbol\" (§7.10)");
            } else if (kept && lex.tok != T_LCURLY) {
                // A missing body is the header's error.
                Expect(T_LCURLY, "function body");
            }
        };
        // A block's member leaves its errors to the block (ParseExternBlock).
        if (nested || inblock) header(nullptr);
        else ParseMembers(sf->brokensig, -1, startp, [&](Ast::DeclMark &kept) { header(&kept); });
        if (!sf->isextern && !sf->brokensig) {
            if (sf->isexport && sf->cname.empty()) sf->cname = string(sf->name);
            // The enclosing function returns when the body ends, on the
            // throw of an error the declaration is lost to included.
            struct FnScope {
                Parser &p;
                SFunction *saved;
                FnScope(Parser &_p, SFunction *sf) : p(_p), saved(_p.curfn) { p.curfn = sf; }
                ~FnScope() { p.curfn = saved; }
            } fs(*this, sf);
            sf->body = ParseBlockExpr("function body");
            if (sf->clause) RequireAtEntry(sf);
        }
        sf->end = PrevEnd();
        if (sf->iscoro && !sf->brokensig) DeclareFrame(sf);
        BindGenericNames(firsttype, sf->generics);
        // Only the root file's `fn main` is the program entry; an imported
        // file's main is ignored entirely (§11.1), letting a runnable file
        // double as an importable library.
        if (!nested && !(sf->name == "main" && fileidx != 0))
            ast.NS(sf->ns).functionmap[sf->name].push_back(sf);
        return Finish(New<FnDecl>(line, sf));
    }

    // `at: ` ahead of a result's type (§7.3).
    SFunction::ResultName ParseResultName(SFunction *sf) {
        if (lex.tok != T_IDENT || lex.PeekTok() != T_COLON) return {};
        SFunction::ResultName r { {}, CurLine() };
        r.name = ExpectIdent("result list");
        for (auto &p : sf->params)
            if (p.name == r.name) Error(cat("result ", r.name, " has the name of a parameter (§7.3)"));
        for (auto &g : sf->generics)
            if (g.name == r.name)
                Error(cat("result ", r.name, " has the name of a generic parameter (§7.3)"));
        for (auto &prev : sf->retnames)
            if (prev.name == r.name) Error(cat("duplicate result name: ", r.name));
        lex.Next();
        return r;
    }

    // `requires cond` and `ensures cond` after a declaration's results
    // (§7.17, §7.18). Names anywhere else.
    bool AtRequires() { return lex.tok == T_IDENT && lex.attr == "requires"; }
    bool AtEnsures() { return lex.tok == T_IDENT && lex.attr == "ensures"; }
    Node *ParseClause(SFunction *sf, bool ensures) {
        auto word = ensures ? "ensures" : "requires";
        auto a = ensures ? "an ensures clause" : "a requires clause";
        auto section = ensures ? " (§7.18)" : " (§7.17)";
        if (sf->isextern)
            Error(cat("extern fn cannot have ", a, ": it has no body to ",
                      ensures ? "prove" : "check", " it in", section));
        if (sf->iscoro)
            Error(cat("coro fn cannot have ", a, ": no call ",
                      ensures ? "waits for its return" : "runs its body", section));
        Role(R_UNARY);
        lex.Next();
        if (lex.tok == T_LCURLY)
            Error(cat(word, " is followed by the condition every ",
                      ensures ? "return establishes" : "call meets", section));
        // The body's `{` follows the clause, as it does an if's condition.
        auto sub = Sub(true);
        auto cond = ParseExpr();
        if (lex.tok == T_IDENT && lex.attr == word)
            Error(cat("a function has one ", word, " clause: join its conditions with &&", section));
        if (lex.tok == T_ASSIGN) Error(cat(a, " compares with ==, not =", section));
        if (lex.tok == T_ARROW) Error(cat(a, " follows the function's results", section));
        return cond;
    }

    // The asserts that check sf's clause, ahead of its body's first statement.
    void RequireAtEntry(SFunction *sf) {
        vector<Node *> checks;
        EachConjunct(sf->clause, [&](Node *cond) {
            auto c = New<Call>(cond->line, New<Ident>(cond->line, "::assert", curns));
            c->args.push_back(cond);
            c->req = ast.NewRequirement({ sf, cond });
            checks.push_back(Finish(c, cond->end));
        });
        auto &stmts = sf->body->stmts;
        stmts.insert(stmts.begin(), checks.begin(), checks.end());
        if (sf->body->brokenat >= 0) sf->body->brokenat += (int)checks.size();
    }

    // What a `coro fn` declares beside the function (§7.16):
    // its frame, a struct of the function's name whose fields are the
    // parameters, followed by the state the coroutine keeps (SStruct::coro);
    // and the function a `resume` of such a frame calls, which takes the
    // frame by reference and the resume value, and has the same body.
    void DeclareFrame(SFunction *sf) {
        auto st = new SStruct();
        ast.structs.push_back(st);
        st->name = sf->name;
        st->ns = sf->ns;
        st->qname = sf->qname;
        st->line = sf->line;
        st->end = sf->end;
        st->doc = sf->doc;
        st->coro = sf;
        st->generics = sf->generics;
        for (auto &p : sf->params) {
            Field f;
            f.name = p.name;
            f.line = p.line;
            f.type = p.type;
            f.defaultval = p.defaultval;
            f.isconst = !p.isvar;
            st->fields.push_back(f);
        }
        // The state's type is each instance's own (TypeCheck::GetStructInst).
        Field state;
        state.name = "coro#";
        state.line = sf->line;
        state.type = ast.voidtype;
        state.hidden = true;
        st->fields.push_back(state);
        sf->frame = st;
        auto rf = new SFunction();
        ast.functions.push_back(rf);
        rf->name = sf->name;
        rf->ns = sf->ns;
        rf->qname = sf->qname;
        rf->line = sf->line;
        rf->end = sf->end;
        rf->generics = sf->generics;
        rf->checkfree = sf->checkfree;
        rf->abortfree = sf->abortfree;
        rf->caps = sf->caps;
        rf->provides = sf->provides;
        rf->body = sf->body;
        rf->broken = sf->broken;
        rf->coro = sf;
        auto ft = NewUnresolvedType(sf->name, sf->line);
        ft->named->ns = sf->ns;
        for (auto &g : sf->generics) ft->named->args.push_back(NewUnresolvedType(g.name, g.line));
        Param frame;
        frame.name = "frame#";
        frame.line = sf->line;
        frame.type = ast.RefTo(ft, sf->line);
        rf->params.push_back(frame);
        if (sf->resumetype) {
            Param resumed;
            resumed.name = "resumed#";
            resumed.line = sf->line;
            resumed.type = sf->resumetype;
            rf->params.push_back(resumed);
        }
        sf->resumefn = rf;
        if (!sf->rets.empty()) {
            // fn(frame#) -> results {
            //     if frame#.coro#.tag# != DONE { abort("..."); }
            //     return frame#.coro#.result#0, ...;
            // }
            auto xf = new SFunction();
            ast.functions.push_back(xf);
            xf->name = sf->name;
            xf->ns = sf->ns;
            xf->qname = sf->qname;
            xf->line = sf->line;
            xf->end = sf->end;
            xf->generics = sf->generics;
            xf->isinline = true;
            xf->iscororesult = true;
            xf->has_rets = true;
            xf->rets = sf->rets;
            xf->params.push_back(frame);
            auto line = sf->line;
            auto statefield = [&](string_view field) {
                return New<Dot>(line, New<Dot>(line, New<Ident>(line, "frame#", curns), "coro#"),
                                field);
            };
            auto fail = New<Block>(line);
            auto abort = New<Call>(line, New<Ident>(line, "::abort", curns));
            abort->args.push_back(New<StrLit>(
                line, cat("result() of a coroutine that has not finished: coro fn ", sf->qname)));
            fail->stmts.push_back(abort);
            auto body = New<Block>(line);
            body->stmts.push_back(New<IfExpr>(
                line, New<Binary>(line, T_NEQ, statefield("tag#"), New<IntLit>(line, CORO_TAG_DONE)),
                fail, nullptr));
            auto ret = New<Return>(line);
            for (size_t i = 0; i < sf->rets.size(); i++)
                ret->vals.push_back(statefield(ast.Intern(cat("result#", i))));
            body->stmts.push_back(ret);
            xf->body = body;
            sf->resultfn = xf;
        }
        ast.NS(st->ns).structmap[st->name] = st;
    }

    VarDecl *ParseVarDecl(bool isglobal) {
        auto line = CurLine();
        auto doc = lex.doc;
        auto reusable = 0;
        if (IsNext(T_REUSABLE)) {
            reusable = RU_SLOTS;
            if (IsNext(T_LBRACKET)) {
                Expect(T_RBRACKET, "reusable[]");
                reusable = RU_SLICES;
            }
        }
        auto isreduce = AtReduce();
        if (isreduce) lex.Next();
        bool isvar, isconst = false;
        if (IsNext(T_VAR)) isvar = true;
        else if (IsNext(T_LET)) isvar = false;
        else if (IsNext(T_CONST)) { isvar = false; isconst = true; }
        else { Error("let, var or const expected"); }
        if (isreduce && !isvar)
            Error("reduce marks a var, which the iterations of a par for or simd for accumulate "
                  "(§11.3): a let or const is never written");
        if (isreduce && isglobal)
            Error("reduce marks a function's local var (§11.3): a global is never a reduction");
        auto vd = New<VarDecl>(line, isvar);
        vd->isconst = isconst;
        vd->isreduce = isreduce;
        vd->reusable = reusable;
        vd->isglobal = isglobal;
        vd->doc = doc;
        for (;;) {
            vd->names.push_back(isglobal ? ParseDeclName("global declaration")
                                         : ExpectIdent("variable declaration"));
            if (!IsNext(T_COMMA)) break;
        }
        vd->ns = curns;
        if (IsNext(T_COLON)) vd->type = ParseType();
        // `x .= e` declares a reference bound to e, where `x = e` would
        // copy a fixed-size pointee (§3.8).
        if (IsNext(T_DOTASSIGN)) vd->byref = true;
        if (vd->byref || IsNext(T_ASSIGN)) {
            for (;;) {
                vd->inits.push_back(ParseExpr());
                if (!IsNext(T_COMMA)) break;
            }
        }
        if (isglobal) {
            // A var global may leave its initial value to its type (§11.1);
            // a let or const one would keep that value for good.
            if (vd->inits.empty() && !vd->isvar)
                Error("let and const global declarations require an initializer");
            if (vd->names.size() != 1) Error("global declarations declare a single name");
            auto name = vd->names[0];
            auto &ns = ast.NS(vd->ns);
            if (ns.globalmap.count(name))
                Error(cat("global name already declared: ", QualifiedStr(vd->ns, name)));
            ns.globalmap[name] = vd;
            ast.globals.push_back(vd);
        }
        return Finish(vd);
    }

    // ------------------------------------------------------------------
    // Types.

    TypeExpr *ParseType() {
        // `const` qualifies the first reference or slice built on the base
        // type (§9.5): `const u8[:]` is a slice of read-only bytes, `const
        // Foo&` a reference to a read-only Foo, `const (u8[:])&` a reference
        // to a read-only slice value. Where no reference or slice follows,
        // the value's contents are read-only: `const i64[3]`.
        // `linear` qualifies the same one (§5.5):
        // `linear Node&` is a handle, `linear u8[:]` a run, `linear Window` a
        // value that is itself the claim. It comes before `const`.
        auto linearq = AtLinear();
        if (linearq) lex.Next();
        auto constq = IsNext(T_CONST);
        auto t = ParseTypePrimary();
        auto qualify = [&](TypeExpr *n) {
            n->cq = constq;
            n->lq = linearq;
            constq = linearq = false;
        };
        // Postfix type operators, applied left to right.
        for (;;) {
            auto line = CurLine();
            switch (lex.tok) {
                case T_LBRACKET: {
                    lex.Next();
                    if (IsNext(T_COLON)) {
                        Expect(T_RBRACKET, "slice type");
                        auto sl = ast.SliceOf(t, line);
                        qualify(sl);
                        t = sl;
                        continue;
                    }
                    auto a = ast.NewType(TY_ARRAY, line);
                    a->arr = ast.NewDetail<TypeArray>();
                    a->arr->sub = t;
                    if (IsNext(T_RBRACKET)) { a->arr->akind = A_VAR; t = a; continue; }
                    if (IsNext(T_DOTDOT)) {
                        a->arr->akind = A_LIMITED;
                        if (lex.tok != T_RBRACKET) a->arr->sizeexpr = ParseTypeSizeExpr();
                    } else if (lex.tok == T_GT) {
                        Role(R_GLUE);
                        lex.Next();
                        if (lex.tok == T_DOTDOT) Role(R_GLUE);
                        Expect(T_DOTDOT, "resizable array type");
                        if (lex.tok == T_LT) Role(R_GLUE);
                        a->arr->akind = IsNext(T_LT) ? A_GROWSHRINK : A_GROW;
                    } else if (IsPrimTypeToken(lex.tok)) {
                        a->arr->akind = A_VAR;
                        a->arr->lenstorage = ParseLengthStorage("array length type");
                    } else {
                        a->arr->akind = A_FIXED;
                        a->arr->sizeexpr = ParseTypeSizeExpr();
                    }
                    Expect(T_RBRACKET, "array type");
                    t = a;
                    continue;
                }
                case T_BITAND: {
                    Role(R_TYPE_POSTFIX);
                    lex.Next();
                    auto r = ast.RefTo(t, line);
                    qualify(r);
                    if (lex.tok == T_LT) Role(R_ANGLE_OPEN);
                    if (IsNext(T_LT)) {
                        r->ref->lenstorage = ParseLengthStorage("relative reference width");
                        // `T&<u32 in pool>`: offsets measured from a named
                        // global pool rather than from the field (§3.9).
                        if (IsNext(T_IN)) {
                            r->ref->poolline = CurLine();
                            r->ref->poolname = ParseStorageName("relative reference pool");
                            r->ref->poolns = curns;
                        }
                        ExpectClosingAngle("relative reference width");
                    }
                    t = r;
                    continue;
                }
                case T_QUESTION: {
                    Role(R_TYPE_POSTFIX);
                    lex.Next();
                    if (t->kind == TY_REF) {
                        // T&? is the same type as T?; the reference becomes nullable.
                        if (t->ref->optional) Error("type is already optional");
                        t->ref->optional = true;
                    } else {
                        auto o = ast.RefTo(t, line, true);
                        qualify(o);
                        t = o;
                    }
                    continue;
                }
                case T_DOTDOT: {
                    Role(R_TYPE_POSTFIX);
                    lex.Next();
                    // Only ADTs have a variable mode; at parse time those are names.
                    if (t->kind != TY_UNRESOLVED)
                        Error("variable mode (..) applies only to ADT type names");
                    if (t->named->varmode) Error("type is already variable-mode");
                    t->named->varmode = true;
                    continue;
                }
                case T_DOT: {
                    lex.Next();
                    auto name = ExpectIdent("variant type");
                    t = ast.VariantOf(t, name, nullptr, line);
                    continue;
                }
                default:
                    if (constq) t = ast.ConstOf(t);
                    if (linearq) t = ast.LinearOf(t);
                    return t;
            }
        }
    }

    // Array length fields and relative reference widths: unsigned storage
    // types and varint only (varint is unsigned-encoded in this position).
    int ParseLengthStorage(const char *context) {
        int s;
        switch (lex.tok) {
            case T_TU8:     s = IS_U8;     break;
            case T_TU16:    s = IS_U16;    break;
            case T_TU32:    s = IS_U32;    break;
            case T_TU64:    s = IS_U64;    break;
            case T_TVARINT: s = IS_VARINT; break;
            default:
                Error(cat("unsigned integer storage type or varint expected in ", context,
                          ", found \'", TokStr(), "\'"));
        }
        lex.Next();
        return s;
    }

    // A constant expression in type position: T[k] sizes, T[..k] capacities.
    Node *ParseTypeSizeExpr() {
        auto sub = Sub();
        return ParseExpr();
    }

    TypeExpr *ParseTypePrimary() {
        auto line = CurLine();
        if (IsPrimTypeToken(lex.tok)) {
            auto t = ast.PrimTypeForToken(lex.tok);
            lex.Next();
            auto upto = lex.tok == T_IDENT && lex.attr == "upto";
            if (t->kind == TY_INT && !forbindtype && (lex.tok == T_IN || upto)) {
                // `u32 in a` / `u32 in? a` / `u32 upto a` (spec §3.11).
                if (!IsUnsigned(t->intstorage))
                    Error(cat("an index type is unsigned (u8, u16, u32 or u64), not ",
                              IntStorageName(t->intstorage)));
                lex.Next();
                auto opt = !upto && lex.tok == T_QUESTION;
                if (opt) lex.Next();
                auto it = ast.NewType(TY_INT, line);
                it->intstorage = t->intstorage;
                it->ix = ast.NewDetail<TypeIndex>();
                it->ix->upto = upto;
                it->ix->opt = opt;
                it->ix->line = CurLine();
                it->ix->name = ParseStorageName(upto ? "bound type" : "index type");
                it->ix->ns = curns;
                // It takes no postfix: `u32 in nodes[>..]` would read as an
                // index into `nodes[>..]`.
                if (lex.tok == T_LBRACKET || lex.tok == T_BITAND || lex.tok == T_QUESTION ||
                    lex.tok == T_DOTDOT || lex.tok == T_DOT)
                    Error(cat("an index type takes no postfix: parenthesize it, as in (",
                              IntStorageName(it->intstorage),
                              upto ? " upto " : opt ? " in? " : " in ", it->ix->name, ")",
                              TokStr()));
                return it;
            }
            return t;
        }
        switch (lex.tok) {
            case T_IDENT: case T_COLONCOLON: {
                string_view written;
                auto t = NewUnresolvedType(ParseQualifiedName("type", &written), line);
                t->named->written = written;
                if (lex.tok == T_LT) Role(R_ANGLE_OPEN);
                if (IsNext(T_LT)) {
                    for (;;) {
                        t->named->args.push_back(ParseType());
                        if (!IsNext(T_COMMA)) break;
                        if (lex.tok == T_GT || lex.tok == T_SHR) break;
                    }
                    ExpectClosingAngle("type argument list");
                }
                return t;
            }
            case T_FN: {
                lex.Next();
                auto t = ast.NewType(TY_FN, line);
                t->fn = ast.NewDetail<TypeFn>();
                if (lex.tok == T_LPAREN) Role(R_LIST);
                if (IsNext(T_LPAREN)) {
                    t->fn->has_sig = true;
                    while (lex.tok != T_RPAREN) {
                        t->fn->args.push_back(ParseType());
                        if (!IsNext(T_COMMA)) break;
                    }
                    Expect(T_RPAREN, "function type");
                    if (IsNext(T_ARROW)) {
                        // Multiple return types in a function *type* need parens.
                        if (lex.tok == T_LPAREN) Role(R_LIST);
                        if (IsNext(T_LPAREN)) {
                            while (lex.tok != T_RPAREN) {
                                t->fn->rets.push_back(ParseType());
                                if (!IsNext(T_COMMA)) break;
                            }
                            Expect(T_RPAREN, "function type return list");
                        } else {
                            t->fn->rets.push_back(ParseType());
                        }
                    }
                }
                return t;
            }
            case T_LPAREN: {
                // Grouping, e.g. (Sexp..&<varint>)[varint].
                lex.Next();
                auto forbind = forbindtype;
                forbindtype = false;
                auto t = ParseType();
                forbindtype = forbind;
                Expect(T_RPAREN, "parenthesized type");
                return t;
            }
            default:
                Error(cat("type expected, found \'", TokStr(), "\'"));
        }
    }

    // ------------------------------------------------------------------
    // Expressions.

    // The expression state a construct parses its parts in: whether a name
    // may be followed by a struct literal or trailing block (no_struct_lit
    // says not), and whether the parts are on a statement's spine
    // (stmt_level). Operands, arguments and bracketed positions leave the
    // spine, so a block-ended construct inside them does not end the
    // statement. The enclosing state returns when the guard ends, on the
    // throw of an error a tentative parse backtracks over included.
    struct Context {
        Parser &p;
        bool nsl, sl, se;
        Context(Parser &_p, bool nostructlit, bool onspine)
            : p(_p), nsl(_p.no_struct_lit), sl(_p.stmt_level), se(_p.stmt_ended) {
            p.no_struct_lit = nostructlit;
            p.stmt_level = onspine;
            p.stmt_ended = false;
        }
        ~Context() {
            p.no_struct_lit = nsl;
            p.stmt_level = sl;
            p.stmt_ended = se;
        }
    };
    // An operand, argument or bracketed position: off the spine, struct
    // literals allowed unless the position says otherwise.
    Context Sub(bool nostructlit = false) { return Context(*this, nostructlit, false); }

    // `yield`, `yield e`, and either with `as V` or `as (V1, V2)` after it
    // (§7.16). The value is a whole expression, as a return's
    // is, so a yield inside a larger one is written in parentheses.
    Node *ParseYield() {
        auto line = CurLine();
        Role(R_UNARY);
        lex.Next();
        auto sub = Sub(no_struct_lit);
        Node *val = nullptr;
        switch (lex.tok) {
            case T_SEMI: case T_RCURLY: case T_RPAREN: case T_RBRACKET: case T_COMMA: case T_AS:
                break;
            default: {
                YieldValue yv(*this, true);
                val = ParseExpr();
            }
        }
        auto y = New<Yield>(line, val);
        if (IsNext(T_AS)) {
            y->hasas = true;
            auto name = [&]() {
                auto l = CurLine();
                if (lex.tok != T_IDENT)
                    Error(cat("after a yield's value, `as` names the variants the yield accepts "
                              "as its answer (§7.16), and \'", TokStr(), "\' is not "
                              "one; a cast of the value is written yield (e as T)"));
                y->as.push_back({ ExpectIdent("the variants a yield accepts"), l });
            };
            if (lex.tok == T_LPAREN) {
                Role(R_LIST);
                lex.Next();
                for (;;) {
                    name();
                    if (!IsNext(T_COMMA) || lex.tok == T_RPAREN) break;
                }
                Expect(T_RPAREN, "the variants a yield accepts");
            } else {
                name();
            }
        }
        return Finish(y);
    }

    Node *ParseExpr() {
        auto line = CurLine();
        if (AtYield()) return ParseYield();
        // `par for`, `simd for`, `par simd for` (§11.3); `par` is a name
        // anywhere else.
        auto par = 0;
        if (lex.tok == T_IDENT && lex.attr == "par" &&
            (lex.PeekTok() == T_FOR || lex.PeekTok() == T_SIMD)) {
            lex.Next();
            par |= PF_PAR;
        }
        if (lex.tok == T_SIMD && (par || lex.PeekTok() == T_FOR)) {
            lex.Next();
            par |= PF_SIMD;
            if (lex.tok != T_FOR) Error("simd before a loop starts a `simd for`: for expected");
        }
        if (par) {
            auto e = ParseFor(par);
            if (stmt_level) stmt_ended = true;
            return e;
        }
        switch (lex.tok) {
            case T_IF: {
                auto e = ParseIf();
                if (stmt_level) stmt_ended = true;
                return e;
            }
            case T_MATCH: {
                auto e = ParseMatch();
                if (stmt_level) stmt_ended = true;
                return e;
            }
            case T_BLOCK: {
                lex.Next();
                auto e = Finish(New<EarlyBlock>(line, ParseBlockExpr("block expression")));
                if (stmt_level) stmt_ended = true;
                return e;
            }
            case T_LCURLY: {
                // A bare block as an expression -- a match arm of several
                // statements, say -- is an ordinary scope, not a `break`
                // target: `break` inside it still leaves the enclosing loop.
                auto e = ParseBlockExpr("block");
                if (stmt_level) stmt_ended = true;
                return e;
            }
            case T_WHILE: {
                lex.Next();
                auto cond = ParseScrutinee();
                auto e = Finish(New<While>(line, cond, ParseBlockExpr("while body")));
                if (stmt_level) stmt_ended = true;
                return e;
            }
            case T_LOOP: {
                lex.Next();
                auto e = Finish(New<LoopExpr>(line, ParseBlockExpr("loop body")));
                if (stmt_level) stmt_ended = true;
                return e;
            }
            case T_FOR: {
                auto e = ParseFor();
                if (stmt_level) stmt_ended = true;
                return e;
            }
            case T_GUARD:
                Error("guard is a statement: it guards the rest of the block it is in");
            case T_DEFER:
                Error("defer is a statement: it runs its body when the block it is in ends");
            case T_RETURN: {
                lex.Next();
                auto sub = Sub(no_struct_lit);
                auto r = New<Return>(line);
                if (lex.tok != T_SEMI && lex.tok != T_RCURLY && !AtReturnFrom()) {
                    for (;;) {
                        r->vals.push_back(ParseExpr());
                        if (!IsNext(T_COMMA)) break;
                    }
                }
                if (AtReturnFrom()) {
                    lex.Next();
                    r->from = ParseQualifiedName("return from");
                    r->ns = curns;
                }
                return Finish(r);
            }
            case T_BREAK: {
                lex.Next();
                auto sub = Sub(no_struct_lit);
                auto val = lex.tok != T_SEMI && lex.tok != T_RCURLY ? ParseExpr() : nullptr;
                return Finish(New<Break>(line, val));
            }
            case T_CONTINUE:
                lex.Next();
                return Finish(New<Continue>(line));
            default:
                return ParseBinary(1);
        }
    }

    // Scrutinee positions (if/while/for/match/guard headers) disallow struct
    // literals and trailing blocks so the following `{` reads as the body.
    Node *ParseScrutinee() {
        auto sub = Sub(true);
        YieldValue yv(*this, false);
        return ParseExpr();
    }

    Node *ParseIf() {
        auto line = CurLine();
        lex.Next();
        auto cond = ParseScrutinee();
        auto thenb = ParseBlockExpr("if body");
        Node *elseb = nullptr;
        if (IsNext(T_ELSE))
            elseb = lex.tok == T_IF ? ParseIf() : ParseBlockExpr("else body");
        return Finish(New<IfExpr>(line, cond, thenb, elseb));
    }

    Node *ParseFor(int par = 0) {
        auto line = CurLine();
        lex.Next();
        if (lex.tok == T_BITAND) Role(R_UNARY);
        auto byref = IsNext(T_BITAND);
        auto var = ExpectIdent("for binding");
        TypeExpr *vartype = nullptr, *idxtype = nullptr;
        string_view idxvar;
        {
            // Restored on the throw of an error a tentative parse backtracks over too.
            struct Scope {
                bool &f, saved;
                Scope(bool &_f) : f(_f), saved(_f) { f = true; }
                ~Scope() { f = saved; }
            } fs(forbindtype);
            if (IsNext(T_COLON)) vartype = ParseType();
            if (IsNext(T_COMMA)) {
                idxvar = ExpectIdent("for index binding");
                if (IsNext(T_COLON)) idxtype = ParseType();
            }
        }
        Expect(T_IN, "for statement");
        Node *iter;
        {
            auto sub = Sub(true);
            iter = ParseExpr();
            if (IsNext(T_DOTDOT)) iter = Finish(New<RangeExpr>(line, iter, ParseExpr()));
        }
        auto f = New<ForLoop>(line, byref, var, idxvar, iter, ParseBlockExpr("for body"));
        f->vartype = vartype;
        f->idxtype = idxtype;
        f->par = par;
        return Finish(f);
    }

    Node *ParseMatch() {
        auto line = CurLine();
        lex.Next();
        auto m = New<MatchExpr>(line, ParseScrutinee());
        auto open = lex.attr.data();
        Expect(T_LCURLY, "match expression");
        ParseArms(m->arms);
        if (ArmsTakeComma(m->arms)) RoleAt(open, R_LIST);
        Expect(T_RCURLY, "match expression");
        if (m->arms.empty()) Error("match must have at least one arm");
        return Finish(m);
    }

    // A match's arms up to its `}`: `pattern => expr`, or a `const for` or
    // `const if` whose fragments are arms, separated by commas, a last comma
    // optional.
    void ParseArms(vector<MatchArm> &arms) {
        auto sub = Sub();
        YieldValue yv(*this, false);
        while (lex.tok != T_RCURLY) {
            MatchArm arm;
            if (lex.tok == T_CONST && lex.PeekTok() == T_FOR) {
                arm.expansion = ParseConstFor(false, true);
            } else if (lex.tok == T_CONST && lex.PeekTok() == T_IF) {
                arm.expansion = ParseConstIf(false, true);
            } else {
                arm.pat = ParsePattern();
                Expect(T_FATARROW, "match arm");
                arm.body = ParseExpr();
            }
            arms.push_back(arm);
            if (!IsNext(T_COMMA)) break;
        }
    }

    // Whether a comma may follow the last arm: not where it ends in a
    // `return` without `from`, whose values a comma would continue, or a
    // `break` with no value, which would take what follows the comma as its
    // value; a `break`'s value ends the arm as the arm would.
    bool ArmsTakeComma(const vector<MatchArm> &arms) {
        if (arms.empty() || !arms.back().body) return true;
        for (auto n = arms.back().body;;) {
            if (auto b = Is<Break>(n)) {
                if (!b->val) return false;
                n = b->val;
                continue;
            }
            if (auto r = Is<Return>(n)) return !r->from.empty();
            return true;
        }
    }

    Pattern ParsePattern() {
        Pattern p;
        auto wildcard = [&]() { return lex.tok == T_IDENT && lex.attr == "_"; };
        if (wildcard()) {
            lex.Next();
            if (lex.tok == T_COMMA) Error("_ cannot be listed with other patterns");
            return p;
        }
        p.kind = P_LIST;
        for (;;) {
            p.items.push_back(ParsePatternItem());
            // A bare name is a variant or, in an integer match, a constant:
            // the scrutinee's type decides (§8.1). Only a lone variant binds
            // its payload: listed variants' payloads differ in type.
            auto &item = p.items.back();
            auto id = Is<Ident>(item.lo);
            if (id && !item.hi && id->name.find("::") == string_view::npos &&
                (lex.tok == T_BITAND || lex.tok == T_IDENT)) {
                auto inlist = "a list of patterns binds no payload: give the variant an arm "
                              "of its own";
                if (p.items.size() > 1) Error(inlist);
                // `Variant &b`: an explicit by-reference payload binding.
                if (lex.tok == T_BITAND) Role(R_UNARY);
                p.byref = IsNext(T_BITAND);
                p.binder = ExpectIdent("match binding");
                if (lex.tok == T_COMMA) Error(inlist);
                return p;
            }
            if (!IsNext(T_COMMA)) return p;
            if (wildcard()) Error("_ cannot be listed with other patterns");
        }
    }

    PatItem ParsePatternItem() {
        PatItem r;
        r.lo = ParsePatternBound();
        if (IsNext(T_DOTDOT)) r.hi = ParsePatternBound();
        return r;
    }

    // An integer pattern's value or range bound: a literal, or the name of
    // a constant, either one negated.
    Node *ParsePatternBound() {
        auto line = CurLine();
        if (lex.tok == T_MINUS) Role(R_UNARY);
        auto neg = IsNext(T_MINUS);
        auto operandline = CurLine();
        if (lex.tok == T_IDENT || lex.tok == T_COLONCOLON) {
            Node *n = Finish(New<Ident>(operandline, ParseQualifiedName("match pattern"), curns));
            return neg ? Finish(New<Unary>(line, T_MINUS, n)) : n;
        }
        if (lex.tok != T_INTLIT)
            Error(cat("integer constant expected in match pattern, found \'", TokStr(), "\'"));
        if (neg && lex.iuns && lex.ival != INT64_MIN)
            Error("negated literal too large for i64");
        // Unsigned arithmetic: the one admitted u64 literal negates to i64.min.
        auto val = neg ? (int64_t)(0u - (uint64_t)lex.ival) : lex.ival;
        auto n = New<IntLit>(line, val, neg ? string_view {} : lex.attr, !neg && lex.iuns);
        lex.Next();
        return Finish(n);
    }

    // Bitwise operators bind tighter than comparisons (as in Rust, unlike
    // C), so `x & mask != 0` tests the masked bits (Appendix D).
    int BinPrec(TType t) {
        switch (t) {
            case T_MUL: case T_DIV: case T_MOD:                return 10;
            case T_PLUS: case T_MINUS:                         return 9;
            case T_SHL: case T_SHR:                            return 8;
            case T_BITAND:                                     return 7;
            case T_XOR:                                        return 6;
            case T_BITOR:                                      return 5;
            case T_LT: case T_GT: case T_LTEQ: case T_GTEQ:    return 4;
            case T_EQ: case T_NEQ: case T_DOTEQ: case T_DOTNEQ: return 3;
            case T_ANDAND:                                     return 2;
            case T_OROR:                                       return 1;
            default:                                           return 0;
        }
    }

    // `from` is a keyword only in `return ... from f` (§7.9): the identifier
    // `from` followed by another identifier. Elsewhere it is an ordinary
    // name, so `from`/`to` parameters stay available.
    bool AtReturnFrom() {
        if (lex.tok != T_IDENT || lex.attr != "from") return false;
        Lexer save = lex;
        lex.Next();
        auto isfrom = lex.tok == T_IDENT || lex.tok == T_COLONCOLON;
        lex = save;
        return isfrom;
    }

    Node *ParseBinary(int minprec) {
        auto l = ParseUnary();
        for (;;) {
            if (stmt_ended) return l;  // A statement-ending trailing block: stop.
            auto prec = BinPrec(lex.tok);
            if (prec < minprec || !prec) return l;
            auto op = lex.tok;
            auto line = CurLine();
            lex.Next();
            Node *r;
            {
                auto sub = Sub(no_struct_lit);
                r = ParseBinary(prec + 1);  // All binary operators left-associate.
            }
            l = Finish(New<Binary>(line, op, l, r));
        }
    }

    Node *ParseUnary() {
        auto line = CurLine();
        switch (lex.tok) {
            case T_MINUS: case T_NOT: case T_BITNOT: case T_BITAND: {
                auto op = lex.tok;
                Role(R_UNARY);
                lex.Next();
                auto sub = Sub(no_struct_lit);
                return Finish(New<Unary>(line, op, ParseUnary()));
            }
            default:
                return ParsePostfix();
        }
    }

    Node *ParsePostfix() {
        auto e = ParsePrimary();
        for (;;) {
            if (stmt_ended) return e;  // A statement-ending trailing block: stop.
            auto line = CurLine();
            switch (lex.tok) {
                case T_LPAREN:
                    // A call is anchored where its callee is.
                    Role(R_LIST);
                    lex.Next();
                    e = ParseCallRest(e, {}, e->line);
                    continue;
                case T_LBRACKET:
                    e = ParseIndexOrSlice(e, line);
                    continue;
                case T_DOT: {
                    lex.Next();
                    if (lex.tok != T_IDENT && !tentative) {
                        // A `.` with no name after it, as an editor asking
                        // for completion has one: reported, and kept as a
                        // Dot with an empty name, which the checker checks
                        // for its object's type and stops the body on
                        // (Dot::incomplete). The statement ends here; what
                        // follows is lost with it or stands on its own.
                        ast.Report(lex.Diagnose(cat("expected identifier in field access, found \'",
                                                    TokStr(), "\'"),
                                                lex.tokline, lex.toklinestart));
                        auto d = Finish(New<Dot>(line, e, string_view(), curns));
                        d->incomplete = true;
                        pendingdot = d;
                        if (curfn) curfn->broken = true;
                        return d;
                    }
                    auto name = ExpectIdent("field access");
                    if (lex.tok == T_LT) {
                        // x.f<T>(...): a UFCS call with type arguments, by
                        // the same rule as f<T>(...); else a comparison.
                        auto nameend = PrevEnd();
                        auto save = lex;
                        auto mark = ast.Mark();
                        auto rolemark = RoleMark();
                        vector<TypeExpr *> tyargs;
                        if (TryParseTyArgs(tyargs)) {
                            if (lex.tok == T_LPAREN) {
                                Role(R_LIST);
                                lex.Next();
                                auto d = Finish(New<Dot>(line, e, name, curns), nameend);
                                e = ParseCallRest(d, std::move(tyargs), d->line);
                                continue;
                            }
                            lex = save;
                            ast.DropSince(mark);
                            DropRoles(rolemark);
                        }
                    }
                    // `Ident.Ident {` is a variant literal; anything else a Dot
                    // (fields, UFCS, payload-less variant constants).
                    if (lex.tok == T_LCURLY && !no_struct_lit && Is<Ident>(e)) {
                        auto base = NewUnresolvedType(Is<Ident>(e)->name, e->line);
                        e = ParseStructLitBody(ast.VariantOf(base, name, nullptr, line), line);
                    } else {
                        e = Finish(New<Dot>(line, e, name, curns));
                    }
                    continue;
                }
                case T_AS: {
                    if (yieldvalue) return e;   // The yield's own (ParseYield).
                    lex.Next();
                    if (lex.tok == T_NOT) Role(R_GLUE_LEFT);
                    auto unchecked = IsNext(T_NOT);
                    e = Finish(New<AsCast>(line, e, ParseType(), unchecked));
                    continue;
                }
                default:
                    return e;
            }
        }
    }

    // Call arguments; the opening paren has been consumed.
    Node *ParseCallRest(Node *callee, vector<TypeExpr *> tyargs, Line line) {
        auto c = New<Call>(line, callee);
        c->tyargs = std::move(tyargs);
        {
            auto sub = Sub();
            YieldValue yv(*this, false);
            while (lex.tok != T_RPAREN) {
                c->args.push_back(ParseExpr());
                if (!IsNext(T_COMMA)) break;
            }
            Expect(T_RPAREN, "call arguments");
        }
        if (lex.tok == T_LCURLY && !no_struct_lit) {
            c->trailing = ParseFunVal();
            // In statement position a trailing block ends the statement.
            if (stmt_level) stmt_ended = true;
        }
        return Finish(c);
    }

    Node *ParseIndexOrSlice(Node *obj, Line line) {
        lex.Next();
        auto sub = Sub();
        YieldValue yv(*this, false);
        Node *lo = nullptr;
        auto lo_from_end = false;
        auto isslice = lex.tok == T_DOTDOT;
        if (!isslice) {
            if (lex.tok == T_XOR) Role(R_UNARY);
            lo_from_end = IsNext(T_XOR);
            lo = ParseExpr();
            isslice = lex.tok == T_DOTDOT;
        }
        Node *result;
        if (isslice) {
            lex.Next();
            auto sl = New<SliceExpr>(line, obj);
            sl->lo = lo;
            sl->lo_from_end = lo_from_end;
            if (lex.tok != T_RBRACKET) {
                if (lex.tok == T_XOR) Role(R_UNARY);
                sl->hi_from_end = IsNext(T_XOR);
                sl->hi = ParseExpr();
            }
            result = sl;
        } else {
            if (lo_from_end) Error("\'^\' bounds are only valid in slices");
            result = New<Index>(line, obj, lo);
        }
        Expect(T_RBRACKET, "indexing");
        return Finish(result);
    }

    Node *ParsePrimary() {
        auto line = CurLine();
        switch (lex.tok) {
            case T_INTLIT: {
                auto n = New<IntLit>(line, lex.ival, lex.attr, lex.iuns);
                lex.Next();
                return Finish(n);
            }
            case T_FLTLIT: {
                auto n = New<FltLit>(line, lex.fval, lex.attr);
                lex.Next();
                return Finish(n);
            }
            case T_STRLIT: {
                auto n = New<StrLit>(line, lex.sval, lex.smultiline);
                lex.Next();
                return Finish(n);
            }
            case T_TRUE:  lex.Next(); return Finish(New<BoolLit>(line, true));
            case T_FALSE: lex.Next(); return Finish(New<BoolLit>(line, false));
            case T_NULLLIT: lex.Next(); return Finish(New<NullLit>(line));
            case T_SELF:  lex.Next(); return Finish(New<SelfRef>(line));
            case T_LPAREN: {
                lex.Next();
                auto sub = Sub();
                YieldValue yv(*this, false);
                auto e = ParseExpr();
                Expect(T_RPAREN, "parenthesized expression");
                return e;
            }
            case T_LBRACKET: return ParseArrayLit(line);
            case T_IDENT: case T_COLONCOLON: {
                if (constcond && lex.tok == T_IDENT && lex.PeekTok() == T_LT &&
                    (lex.attr == "has_default" || lex.attr == "same" || lex.attr == "holds_linear"))
                    return ParseConstQuery(line);
                if (AtYield())
                    Error("a yield inside a larger expression is written in parentheses: "
                          "(yield ...)");
                auto name = ParseQualifiedName("expression");
                auto nameend = PrevEnd();
                if (lex.tok == T_LT) {
                    // Possibly f<T>(...), Name<T> { ... }, the variant
                    // literal Name<T>.Variant { ... }, or the variant
                    // constant Name<T>.Variant; backtrack if not.
                    vector<TypeExpr *> tyargs;
                    if (TryParseTyArgs(tyargs)) {
                        if (lex.tok == T_LPAREN) Role(R_LIST);
                        if (IsNext(T_LPAREN))
                            return ParseCallRest(Finish(New<Ident>(line, name, curns), nameend),
                                                 std::move(tyargs), line);
                        auto t = NewUnresolvedType(name, line);
                        t->named->args = std::move(tyargs);
                        if (lex.tok == T_DOT) {
                            auto dotline = CurLine();
                            lex.Next();
                            auto vname = ExpectIdent("variant literal");
                            if (lex.tok == T_LCURLY && !no_struct_lit)
                                return ParseStructLitBody(ast.VariantOf(t, vname, nullptr, line), line);
                            auto d = Finish(New<Dot>(dotline, Finish(New<Ident>(line, name, curns), nameend),
                                                     vname, curns));
                            d->enumtype = t;
                            return d;
                        }
                        return ParseStructLitBody(t, line);
                    }
                }
                if (lex.tok == T_LCURLY && !no_struct_lit) {
                    return ParseStructLitBody(NewUnresolvedType(name, line), line);
                }
                return Finish(New<Ident>(line, name, curns), nameend);
            }
            default:
                Error(cat("expression expected, found \'", TokStr(), "\'"));
        }
    }

    // Tentatively parse `<` type, ... `>` immediately followed by `(`, `{` or
    // `.ident`; restores the lexer and returns false when it is really a
    // comparison. No operand starts with `.`, so `a < b > .c` is none.
    // Backtracking also deletes the types parsed meanwhile, and any function
    // a block in an array size among them declared: resolution would take
    // them for written ones, and the `ns::limit` of `a < ns::limit` is no type.
    bool TryParseTyArgs(vector<TypeExpr *> &tyargs) {
        auto save = lex;
        auto mark = ast.Mark();
        auto rolemark = RoleMark();
        auto backtrack = [&]() {
            lex = save;
            tyargs.clear();
            ast.DropSince(mark);
            DropRoles(rolemark);
            return false;
        };
        Tentatively t(*this);
        Role(R_ANGLE_OPEN);
        lex.Next();  // The '<'.
        if (lex.tok != T_IDENT && lex.tok != T_COLONCOLON && lex.tok != T_CONST &&
            lex.tok != T_FN && lex.tok != T_LPAREN && !IsPrimTypeToken(lex.tok))
            return backtrack();
        try {
            for (;;) {
                tyargs.push_back(ParseType());
                if (!IsNext(T_COMMA)) break;
                if (lex.tok == T_GT || lex.tok == T_SHR) break;
            }
            if (lex.tok == T_SHR) {
                Role(R_ANGLE_CLOSE);
                lex.tok = T_GT;
            } else if (lex.tok == T_GT) {
                Role(R_ANGLE_CLOSE);
                lex.Next();
            } else {
                return backtrack();
            }
            if (lex.tok == T_LPAREN || (lex.tok == T_LCURLY && !no_struct_lit)) return true;
            if (lex.tok == T_DOT) {
                // Name<T>.Variant, with a payload or without.
                auto save2 = lex;
                lex.Next();
                auto ident = lex.tok == T_IDENT;
                lex = save2;  // Leave the '.' for the caller.
                if (ident) return true;
            }
        } catch (CompileError &) {}
        return backtrack();
    }

    Node *ParseArrayLit(Line line) {
        auto open = lex.attr.data();
        lex.Next();
        auto a = New<ArrayLit>(line);
        auto sub = Sub();
        YieldValue yv(*this, false);
        if (lex.tok == T_DOTDOT) {
            // [..cap]: an empty limited array with a construction-time
            // capacity (§5.3).
            lex.Next();
            a->capexpr = ParseExpr();
        } else if (lex.tok != T_RBRACKET) {
            auto first = ParseExpr();
            if (IsNext(T_SEMI)) {
                a->fillval = first;
                a->fillcount = ParseExpr();
            } else {
                RoleAt(open, R_LIST);
                a->elems.push_back(first);
                while (IsNext(T_COMMA) && lex.tok != T_RBRACKET)
                    a->elems.push_back(ParseExpr());
            }
        }
        Expect(T_RBRACKET, "array literal");
        return Finish(a);
    }

    ConstFor *ParseConstFor(bool initializers, bool arms = false) {
        auto cf = New<ConstFor>(CurLine());
        Expect(T_CONST, "const for");
        Expect(T_FOR, "const for");
        if (lex.tok == T_LT) Role(R_ANGLE_OPEN);
        Expect(T_LT, "const for bindings");
        do {
            auto name = ExpectIdent("const for binding");
            if (find(cf->names.begin(), cf->names.end(), name) != cf->names.end())
                Error(cat("duplicate const for binding: ", name));
            cf->names.push_back(name);
            if (!IsNext(T_COMMA)) break;
        } while (lex.tok != T_GT);
        ExpectClosingAngle("const for bindings");
        Expect(T_IN, "const for");
        if (lex.tok == T_LBRACKET) Role(R_LIST);
        if (IsNext(T_LBRACKET)) {
            cf->source = ES_CONSTANTS;
            auto sub = Sub();
            while (lex.tok != T_RBRACKET) {
                cf->constants.push_back(ParseExpr());
                if (!IsNext(T_COMMA)) break;
            }
            Expect(T_RBRACKET, "const for constant list");
        } else {
            auto query = ExpectIdent("const for source");
            if (query != "fields" && query != "types" && query != "variants")
                Error("const for source must be fields<T>, variants<E>, types<...>, or [constants]");
            cf->source = query == "fields" ? ES_FIELDS : query == "variants" ? ES_VARIANTS : ES_TYPES;
            if (lex.tok == T_LT) Role(R_ANGLE_OPEN);
            Expect(T_LT, "const for source");
            while (lex.tok != T_GT && lex.tok != T_SHR) {
                cf->types.push_back(ParseType());
                if (!IsNext(T_COMMA)) break;
            }
            ExpectClosingAngle("const for source");
            if (cf->source == ES_FIELDS && cf->types.size() != 1)
                Error("fields requires exactly one type");
            if (cf->source == ES_VARIANTS && cf->types.size() != 1)
                Error("variants requires exactly one type");
        }
        if (cf->source == ES_FIELDS) {
            if (cf->names.size() != 2 && cf->names.size() != 3)
                Error("fields requires two or three bindings");
        } else {
            auto arity = cf->source == ES_VARIANTS ? 2u : 1u;
            if (cf->names.size() != arity)
                Error(cat("const for source requires exactly ", arity, " binding(s)"));
        }
        if (initializers) {
            bool defaults = false;
            ParseInitList(cf->inits, defaults, true);
        } else if (arms) {
            cf->armfragments = true;
            auto open = lex.attr.data();
            Expect(T_LCURLY, "const for arms");
            ParseArms(cf->arms);
            if (ArmsTakeComma(cf->arms)) RoleAt(open, R_LIST);
            Expect(T_RCURLY, "const for arms");
        } else {
            cf->body = ParseBlockExpr("const for body");
        }
        return Finish(cf);
    }

    // A query of a `const if` condition (spec §6.5): `has_default<A>`
    // of an accessor binding, `same<T1, T2>` of two types, or `holds_linear<T>`
    // of one. Not a call: the angle brackets hold what is known during
    // specialization.
    Node *ParseConstQuery(Line line) {
        auto kind = lex.attr == "same" ? Q_SAME
                  : lex.attr == "holds_linear" ? Q_HOLDS_LINEAR : Q_HAS_DEFAULT;
        lex.Next();
        auto q = New<ConstQuery>(line, kind, string_view {});
        Role(R_ANGLE_OPEN);
        Expect(T_LT, "const if query");
        if (kind == Q_HAS_DEFAULT) {
            q->name = ExpectIdent("has_default");
        } else if (kind == Q_HOLDS_LINEAR) {
            q->types.push_back(ParseType());
            if (lex.tok == T_COMMA) Error("holds_linear takes exactly one type");
        } else {
            q->types.push_back(ParseType());
            Expect(T_COMMA, "same, which takes two types");
            q->types.push_back(ParseType());
            if (lex.tok == T_COMMA) Error("same takes exactly two types");
        }
        ExpectClosingAngle("const if query");
        return Finish(q);
    }

    // `const assert` begins a compile-time assertion, unless `assert` is the
    // name of a constant the statement declares.
    bool AtConstAssert() {
        if (lex.tok != T_CONST || lex.PeekTok() != T_IDENT) return false;
        Lexer ahead = lex;
        ahead.Next();
        if (ahead.attr != "assert") return false;
        auto after = ahead.PeekTok();
        return after != T_ASSIGN && after != T_DOTASSIGN && after != T_COLON && after != T_COMMA;
    }

    // `const assert c, "message";` (spec §6.5): c is a condition as
    // a `const if` takes one.
    Node *ParseConstAssert() {
        auto line = CurLine();
        Expect(T_CONST, "const assert");
        lex.Next();
        Node *cond;
        {
            CondScope cs(*this);
            cond = ParseExpr();
        }
        Expect(T_COMMA, "const assert, which takes a message after its condition");
        if (lex.tok != T_STRLIT)
            Error(cat("const assert takes a string literal as its message, found '", TokStr(),
                      "'"));
        auto msg = New<StrLit>(CurLine(), lex.sval, lex.smultiline);
        lex.Next();
        Finish(msg);
        Expect(T_SEMI, "const assert");
        return Finish(New<ConstAssert>(line, cond, msg));
    }

    // `const if c { ... } else const if d { ... } else { ... }`, each branch
    // holding fragments of the enclosing list's category (spec §6.5).
    ConstIf *ParseConstIf(bool initializers, bool arms = false) {
        auto ci = New<ConstIf>(CurLine());
        ci->armfragments = arms;
        Expect(T_CONST, "const if");
        auto conditional = true;
        for (;;) {
            ConstIfBranch br;
            if (conditional) {
                Expect(T_IF, "const if");
                CondScope cs(*this);
                br.cond = ParseScrutinee();
            }
            if (initializers) {
                bool defaults = false;
                ParseInitList(br.inits, defaults, true);
            } else if (arms) {
                auto open = lex.attr.data();
                Expect(T_LCURLY, "const if arms");
                ParseArms(br.arms);
                if (ArmsTakeComma(br.arms)) RoleAt(open, R_LIST);
                Expect(T_RCURLY, "const if arms");
            } else {
                br.body = ParseBlockExpr("const if body");
            }
            ci->branches.push_back(br);
            if (!conditional || !IsNext(T_ELSE)) break;
            // Whether an `else if` is compile-time or runtime would be invisible
            // at the keyword: a chain repeats `const`.
            if (lex.tok == T_IF)
                Error("else if after const if: write else const if for a compile-time "
                      "condition, or else { if ... } for a runtime one");
            conditional = IsNext(T_CONST);
        }
        return Finish(ci);
    }

    void ParseInitList(vector<FieldInit> &inits, bool &defaultall, bool fragment = false) {
        if (lex.tok == T_LCURLY) Role(R_LIST);
        Expect(T_LCURLY, "constructor initializers");
        auto sub = Sub();
        YieldValue yv(*this, false);
        while (lex.tok != T_RCURLY) {
            // A trailing `..` fills in every field not given (§4.2).
            if (IsNext(T_DOTDOT)) {
                if (fragment) Error("trailing .. belongs to the whole constructor, not a const for fragment");
                defaultall = true;
                break;
            }
            FieldInit fi;
            if (lex.tok == T_CONST && (lex.PeekTok() == T_FOR || lex.PeekTok() == T_IF)) {
                fi.val = lex.PeekTok() == T_FOR ? (Node *)ParseConstFor(true) : ParseConstIf(true);
                inits.push_back(fi);
                if (!IsNext(T_COMMA)) break;
                continue;
            }
            if (lex.tok == T_IDENT) {
                // Only an `ident :` pair is a named initializer.
                auto save2 = lex;
                auto name = lex.attr;
                lex.Next();
                if (IsNext(T_COLON)) fi.name = name; else lex = save2;
            }
            fi.val = ParseExpr();
            inits.push_back(fi);
            if (!IsNext(T_COMMA)) break;
        }
        Expect(T_RCURLY, "struct literal");
    }

    StructLit *ParseStructLitBody(TypeExpr *type, Line line) {
        auto sl = New<StructLit>(line, type);
        ParseInitList(sl->inits, sl->defaultall);
        Finish(sl);
        auto named = 0;
        for (auto &fi : sl->inits) {
            // Empty expansions may disappear; mixed-form checks follow flattening.
            if (Is<ConstFor>(fi.val) || Is<ConstIf>(fi.val)) return sl;
            named += !fi.name.empty();
        }
        if (named && named != (int)sl->inits.size())
            Error("struct literal mixes named and positional initializers");
        return sl;
    }

    FunVal *ParseFunVal() {
        auto line = CurLine();
        if (lex.tok == T_LCURLY) Role(R_FUNVAL);
        Expect(T_LCURLY, "function value");
        auto b = New<Block>(line);
        auto fv = New<FunVal>(line, b);
        if (lex.tok == T_IDENT || lex.tok == T_VAR) {
            // Tentative `params =>` prefix; else the body starts right away
            // with an implicit `it` parameter.
            auto save = lex;
            auto mark = ast.Mark();
            auto rolemark = RoleMark();
            vector<Param> params;
            auto ok = true;
            // The lexer at a parameter named as an earlier one: raised inside
            // the tentative prefix, the error would only backtrack it, so it
            // is raised from there once the prefix stands.
            optional<Lexer> dup;
            try {
                Tentatively t(*this);
                for (;;) {
                    Param p;
                    p.isvar = IsNext(T_VAR);
                    if (lex.tok != T_IDENT) { ok = false; break; }
                    p.line = CurLine();
                    p.name = lex.attr;
                    for (auto &prev : params)
                        if (prev.name == p.name && !dup) dup = lex;
                    lex.Next();
                    if (IsNext(T_COLON)) p.type = ParseType();
                    params.push_back(p);
                    if (!IsNext(T_COMMA)) break;
                }
                if (!ok || !IsNext(T_FATARROW)) ok = false;
            } catch (CompileError &) { ok = false; }
            if (ok) {
                if (dup) {
                    dup->silent = lex.silent;
                    dup->Error(cat("duplicate parameter name: ", dup->attr));
                }
                fv->params = std::move(params);
                fv->explicit_params = true;
            } else {
                lex = save;
                ast.DropSince(mark);
                DropRoles(rolemark);
            }
        }
        ParseBlockBody(b);
        Finish(b);
        return Finish(fv);
    }

    // ------------------------------------------------------------------
    // Blocks and statements.

    Block *ParseBlockExpr(const char *context) {
        auto line = CurLine();
        Expect(T_LCURLY, context);
        auto b = New<Block>(line);
        ParseBlockBody(b);
        return Finish(b);
    }

    // The '{' has been consumed; consumes the closing '}'. A statement an
    // error is raised in is reported and lost, with any nested function it
    // declared, and the parse goes on at the next one or after the block's
    // `}` (Resync); the block records where it lost one (Block::brokenat)
    // and the function being parsed that its body did (SFunction::broken).
    void ParseBlockBody(Block *b) {
        auto ctx = Sub();
        YieldValue yv(*this, false);
        for (;;) {
            stmt_level = false;
            stmt_ended = false;
            if (IsNext(T_RCURLY)) break;
            if (lex.tok == T_EOF && eoferror) return;
            auto nfunctions = ast.functions.size();
            auto startp = lex.attr.data();
            auto stmtdepth = lex.DepthBefore();
            pendingdot = nullptr;
            try {
                if (!ParseStatement(b)) return;
            } catch (CompileError &e) {
                if (tentative) throw;
                // An incomplete `.` was reported already, and the error
                // that followed it is a consequence: the `.` stands as the
                // statement instead, so that a completion finds it.
                if (pendingdot) {
                    b->stmts.push_back(pendingdot);
                } else {
                    Report(e);
                    for (auto i = nfunctions; i < ast.functions.size(); i++) delete ast.functions[i];
                    ast.functions.resize(nfunctions);
                }
                pendingdot = nullptr;
                if (b->brokenat < 0) b->brokenat = (int)b->stmts.size();
                if (curfn) curfn->broken = true;
                if (Resync(false, startp, stmtdepth)) return;
            }
        }
    }

    // One statement of b, or its tail; returns false once the block has
    // ended (its `}` consumed, by a guard's rest of the block included).
    bool ParseStatement(Block *b) {
        if (AtFnModifier())
            goto nestedfndecl;
        if (AtReduce()) {
            auto vd = ParseVarDecl(false);
            Expect(T_SEMI, "variable declaration");
            b->stmts.push_back(vd);
            return true;
        }
        switch (lex.tok) {
            case T_LET: case T_VAR: case T_CONST: case T_REUSABLE: {
                if (lex.tok == T_CONST && lex.PeekTok() == T_FOR) {
                    b->stmts.push_back(ParseConstFor(false));
                    return true;
                }
                if (lex.tok == T_CONST && lex.PeekTok() == T_IF) {
                    b->stmts.push_back(ParseConstIf(false));
                    return true;
                }
                if (AtConstAssert()) {
                    b->stmts.push_back(ParseConstAssert());
                    return true;
                }
                auto vd = ParseVarDecl(false);
                Expect(T_SEMI, "variable declaration");
                b->stmts.push_back(vd);
                return true;
            }
            case T_SIMD:
                if (lex.PeekTok() == T_FOR) break;   // A `simd for` loop (§11.3).
                [[fallthrough]];
            case T_RECURSIVE: case T_FN: case T_THREADFN: case T_EXTERN: case T_EXPORT:
            nestedfndecl:
                b->stmts.push_back(ParseFnDecl(true));
                return true;
            case T_GUARD:
                ParseGuard(b);
                return false;
            case T_DEFER:
                b->stmts.push_back(ParseDefer());
                return true;
            default: break;
        }
        return ParseExprStatement(b, true);
    }

    // The statements that start with an expression: an assignment, an
    // increment, several targets taking a call's results, or the expression
    // itself for its effect; and the block's tail, where `tailok`, which ends
    // the block (returns false). Without it the statement must end in a `;`
    // or be a block-ended construct.
    bool ParseExprStatement(Block *b, bool tailok) {
        stmt_level = true;
        auto e = ParseExpr();
        stmt_level = false;
        auto line = CurLine();
        if (!stmt_ended) {
            switch (lex.tok) {
                case T_ASSIGN: case T_DOTASSIGN: case T_PLUSEQ: case T_MINUSEQ:
                case T_MULEQ: case T_DIVEQ: case T_MODEQ: case T_ANDEQ: case T_OREQ:
                case T_XOREQ: case T_SHLEQ: case T_SHREQ: {
                    auto op = lex.tok;
                    lex.Next();
                    auto rhs = ParseExpr();
                    Expect(T_SEMI, "assignment statement");
                    b->stmts.push_back(Finish(New<Assign>(line, op, e, rhs)));
                    return true;
                }
                case T_INC: case T_DEC: {
                    auto op = lex.tok;
                    lex.Next();
                    Expect(T_SEMI, "increment statement");
                    b->stmts.push_back(Finish(New<IncDec>(line, op, e)));
                    return true;
                }
                case T_COMMA:
                    b->stmts.push_back(ParseMultiAssign(e, line));
                    return true;
                default: break;
            }
        }
        if (IsNext(T_SEMI)) {  // A ';' is always accepted, even when optional.
            b->stmts.push_back(e);
            return true;
        }
        if (tailok && IsNext(T_RCURLY)) {
            b->tail = e;  // Trailing expression: the block's value.
            return false;
        }
        // Block-ended constructs stand as statements without a semicolon.
        if (stmt_ended) {
            b->stmts.push_back(e);
            return true;
        }
        if (auto id = Is<Ident>(e); id && id->name == "yield")
            Error(cat("yield suspends a coro fn, and this is not the body of one; here it is a "
                      "name, and \'", TokStr(), "\' cannot follow it"));
        Error(cat("\';\' expected after expression, found \'", TokStr(), "\'"));
    }

    // `defer { ... }` and `defer s;` (§6.6), the latter a body of the one
    // statement s, which is one of the expression statements: a declaration
    // would be out of scope as soon as it ran, and a guard guards the rest
    // of a block, which the body has none of.
    Node *ParseDefer() {
        auto line = CurLine();
        lex.Next();
        Block *body;
        if (lex.tok == T_LCURLY) {
            body = ParseBlockExpr("defer body");
            IsNext(T_SEMI);  // A redundant ';' after the block.
        } else {
            switch (lex.tok) {
                case T_LET: case T_VAR: case T_CONST: case T_REUSABLE: case T_GUARD: case T_DEFER:
                case T_FN: case T_RECURSIVE: case T_THREADFN: case T_EXTERN: case T_EXPORT:
                case T_SIMD:
                    Error(cat("defer takes a statement or a block, not `", TokStr(), "`"));
                default:
                    if (AtFnModifier())
                        Error(cat("defer takes a statement or a block, not `", TokStr(), "`"));
                    break;
            }
            body = New<Block>(line);
            stmt_ended = false;
            ParseExprStatement(body, false);
            Finish(body);
        }
        return Finish(New<Defer>(line, body));
    }

    // `a, b = f();` assigns a call's results to places that exist (§7.1),
    // as `{ let r1, r2 = f(); a = r1; b = r2; }` does: the call runs first,
    // then each target is assigned in order. The results' names cannot be
    // written, so nothing else sees them, and the dump writes the statement
    // back as it was (Block::Dump). `first` is the first target, followed
    // by the comma.
    Node *ParseMultiAssign(Node *first, Line line) {
        vector<Node *> targets = { first };
        while (IsNext(T_COMMA)) targets.push_back(ParseExpr());
        switch (lex.tok) {
            case T_DOTASSIGN: case T_PLUSEQ: case T_MINUSEQ: case T_MULEQ: case T_DIVEQ:
            case T_MODEQ: case T_ANDEQ: case T_OREQ: case T_XOREQ: case T_SHLEQ: case T_SHREQ:
                Error(cat("several targets take a call's results with `=` alone, not `",
                          TokStr(), "` (§7.1)"));
            default: break;
        }
        if (lex.tok != T_ASSIGN)
            Error("several values exist only in `return a, b;` and in a call's results,"
                  " so a block or branch cannot end in `a, b`: return from each branch"
                  " instead (§7.1)");
        lex.Next();
        auto rhs = ParseExpr();
        Expect(T_SEMI, "assignment statement");
        auto b = Finish(New<Block>(line));
        auto vd = Finish(New<VarDecl>(line, false));
        vd->results = true;
        for (size_t i = 0; i < targets.size(); i++)
            vd->names.push_back(ast.Intern(cat("result#", i + 1)));
        vd->inits.push_back(rhs);
        b->stmts.push_back(vd);
        for (size_t i = 0; i < targets.size(); i++)
            b->stmts.push_back(Finish(New<Assign>(line, T_ASSIGN, targets[i],
                                                  Finish(New<Ident>(line, vd->names[i])))));
        return b;
    }

    // `guard c; rest` is `if c { rest }`, and `guard c else { s } rest` is
    // `if c { rest } else { s }` (§6.4), where rest is the rest of the block
    // the guard is in: nothing after the parser sees a guard. The if stands
    // where the guard did, as the block's value where rest ends in one and
    // as its last statement otherwise.
    void ParseGuard(Block *b) {
        auto line = CurLine();
        lex.Next();
        auto cond = ParseScrutinee();
        Block *elseb = nullptr;
        if (IsNext(T_ELSE)) {
            elseb = ParseBlockExpr("guard else");
            IsNext(T_SEMI);  // A redundant ';' after the block.
        } else {
            Expect(T_SEMI, "guard");
        }
        auto rest = New<Block>(line);
        ParseBlockBody(rest);  // Through the '}' that ends b.
        Finish(rest);
        auto ife = Finish(New<IfExpr>(line, cond, rest, elseb));
        if (rest->tail) b->tail = ife; else b->stmts.push_back(ife);
    }
};

}  // namespace goose
