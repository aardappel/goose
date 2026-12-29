// Run adjacent requests through the real handler, without a reader thread or
// background analysis between them. Keep the compiler's normal include order.
#define main goose_original_main
#include "../src/main.cpp"
#undef main

using namespace goose;

static void Require(bool ok, const string &message) {
    if (!ok) throw runtime_error(message);
}

static void Handle(Server &server, const string &method, const string &params, bool request = true) {
    Message m;
    m.method = method;
    m.id = request ? "1" : "";
    m.json = ParseJson("{\"params\":" + params + "}");
    Require(server.Handle(m), "server stopped at " + method);
}

static string DocumentParams(const string &uri, const string &text, bool change = false) {
    JsonOut j;
    j.BeginObject();
    j.Key("textDocument");
    j.BeginObject();
    j.Member("uri", uri);
    j.Member("version", change ? 2 : 1);
    if (!change) {
        j.Member("languageId", "goose");
        j.Member("text", text);
    }
    j.EndObject();
    if (change) {
        j.Key("contentChanges");
        j.BeginArray();
        j.BeginObject();
        j.Member("text", text);
        j.EndObject();
        j.EndArray();
    }
    j.EndObject();
    return j.s;
}

static string PosAt(const string &uri, int line, int ch) {
    JsonOut j;
    j.BeginObject();
    j.Key("textDocument");
    j.BeginObject();
    j.Member("uri", uri);
    j.EndObject();
    j.Key("position");
    j.BeginObject();
    j.Member("line", line);
    j.Member("character", ch);
    j.EndObject();
    j.EndObject();
    return j.s;
}

static string Position(const string &uri, int line) {
    return PosAt(uri, line, 3);
}

static string Item(Server &server, const string &uri, int line) {
    JsonOut j;
    Require(PrepareCallHierarchy(server.ws, ParseJson(Position(uri, line)), j), "cannot prepare item");
    auto items = ParseJson(j.s);
    Require(items.kind == Json::ARRAY && items.arr.size() == 1, "expected one item");
    return "{\"item\":" + j.s.substr(1, j.s.size() - 2) + "}";
}

static bool Graph(Server &server, const string &caller, const string &a, const string &b, bool changed) {
    auto calls = [&](const string &item, bool incoming, const string &name) {
        JsonOut j;
        auto params = ParseJson(item);
        auto ok = incoming ? IncomingCalls(server.ws, params, j) : OutgoingCalls(server.ws, params, j);
        Require(ok, "cannot resolve saved item");
        auto result = ParseJson(j.s);
        Require(result.kind == Json::ARRAY, "expected call array");
        if (name.empty()) return result.arr.empty();
        if (result.arr.size() != 1) return false;
        auto fn = result.arr[0].Get(incoming ? "from" : "to");
        return fn && JsonStr(fn->Get("name")) == name;
    };
    return calls(caller, false, changed ? "b" : "a") &&
           calls(a, true, changed ? "" : "caller") &&
           calls(b, true, changed ? "caller" : "");
}

static void CheckFileUris() {
    Require(PathOfUri("file://localhost/home/a%20b%23%25.goose", false) == "/home/a b#%.goose",
            "localhost POSIX file URI");
    Require(PathOfUri("file://LOCALHOST/c%3A/dir/a.goose", true) == "c:/dir/a.goose",
            "localhost Windows drive URI");
    Require(UriOfPath(R"(C:\dir\a b.goose)", true) == "file:///c%3A/dir/a%20b.goose",
            "Windows drive URI encoding");
    Require(PathOfUri("file:///c%3A/dir/a%20b.goose", true) == "c:/dir/a b.goose",
            "Windows drive URI decoding");
    Require(UriOfPath("/home/a b#%.goose", false) == "file:///home/a%20b%23%25.goose",
            "POSIX URI encoding");
    Require(PathOfUri("file://server/share/a.goose", false).empty(),
            "remote authority must not name a relative POSIX file");
    Require(UriOfPath("//server/share/a.goose", false) == "file:////server/share/a.goose",
            "POSIX double slash must not become a remote authority");
    auto unc = R"(\\server\share\a b#%.goose)";
    auto uri = UriOfPath(unc, true);
    Require(uri == "file://server/share/a%20b%23%25.goose", "UNC URI encoding");
    Require(PathOfUri(uri, true) == ForwardSlashes(unc), "UNC URI round trip");
    Require(PathOfUri("file:////server/share/a.goose", true) == "//server/share/a.goose",
            "legacy empty-authority UNC URI");
    Require(PathOfUri(UriOfPath("//localhost/share/a.goose", true), true) == "//localhost/share/a.goose",
            "UNC path to a localhost share must retain both leading slashes");
    Require(PathOfUri("file://server", true).empty(), "URI with authority but no absolute path");
    Require(PathOfUri("file://bad%2Fhost/share/a.goose", true).empty(), "escaped separator in authority");
}

int main(int argc, char **argv) {
    try {
        Require(argc == 3, "usage: goose_lsp_test STDLIB FIXTURE");
        CheckFileUris();
        package_nofetch = true;
        const auto uri = UriOfPath(CanonicalPath(argv[2]));
        const string before = "fn a() -> i64 { 1 }\nfn b() -> i64 { 2 }\nfn caller() -> i64 { a() }\n";
        const string after = "fn a() -> i64 { 1 }\nfn b() -> i64 { 2 }\nfn caller() -> i64 { b() }\n";
        int failures = 0;
        // Completed members of a broken extern block remain callable.
        for (const string source : {
                 "fn main() { foo(); }\nextern \"lib\" { fn foo();\n",
                 "extern \"lib\" { fn foo(); } @\nfn main() { foo(); }\n" }) {
            Server server(ExePath(argv[0]), argv[1]);
            server.ws.Open(uri, source);
            server.ws.Settle();
            auto root = server.ws.FindRoot(PathKey(argv[2]));
            Require(root && root->analysis && root->analysis->diags.size() == 1,
                    "expected only the extern block's syntax error");
            auto &ast = *root->analysis->ast;
            auto &fns = ast.LookupFunctions("foo", "");
            Require(fns.size() == 1 && find(ast.functions.begin(), ast.functions.end(), fns[0]) != ast.functions.end()
                    && fns[0]->isextern && fns[0]->dylib == "lib", "lost the extern member");
        }
        // Each query must settle on its own, including a newly added caller.
        for (int first = 0; first < 3; first++) {
            Server server(ExePath(argv[0]), argv[1]);
            Handle(server, "initialize", "{\"capabilities\":{}}");
            Handle(server, "textDocument/didOpen", DocumentParams(uri, before), false);
            Handle(server, "textDocument/prepareCallHierarchy", Position(uri, 2));
            auto caller = Item(server, uri, 2), a = Item(server, uri, 0), b = Item(server, uri, 1);
            Require(Graph(server, caller, a, b, false), "initial graph is wrong");
            auto root = server.ws.FindRoot(PathKey(argv[2]));
            Require(root && root->analysis && !root->dirty, "initial analysis is absent or dirty");
            Handle(server, "textDocument/didChange", DocumentParams(uri, after, true), false);
            Require(root->dirty && root->analysis, "change did not retain dirty analysis");
            const string method = first == 0 ? "callHierarchy/outgoingCalls" : "callHierarchy/incomingCalls";
            Handle(server, method, first == 0 ? caller : first == 1 ? a : b);
            if (!Graph(server, caller, a, b, true) || root->dirty) {
                fprintf(stderr, "FAIL: stale graph after %s (%s)\n", method.c_str(),
                        first == 0 ? "caller" : first == 1 ? "a" : "b");
                failures++;
            }
            // The same saved items must also work after a document request.
            Handle(server, "textDocument/prepareCallHierarchy", Position(uri, 2));
            Require(Graph(server, caller, a, b, true) && !root->dirty, "settled graph is wrong");
        }
        // Alias uses, FunVal binder hover, multiline dot + generic slice UFCS completion.
        {
            Server server(ExePath(argv[0]), argv[1]);
            Handle(server, "initialize", "{\"capabilities\":{}}");
            const string src =
                "import std;\n"
                "type Score = i64;\n"
                "struct Box { val: Score }\n"
                "fn make_box(x: Score) -> Box { Box { val: x } }\n"
                "fn apply<F>(x: i64) -> i64 { F(x) }\n"
                "fn demo() {\n"
                "    let y = apply(5) { v => v + 1 };\n"
                "    var xs: i64[>..] = [3, 1, 2];\n"
                "    let b = make_box(y)\n"
                "        .val;\n"
                "    xs.\n"
                "}\n";
            Handle(server, "textDocument/didOpen", DocumentParams(uri, src), false);
            server.ws.Settle();

            // Hover & definition & references & rename on `Score` use at line 2 col 18.
            JsonOut hj;
            Require(Hover(server.ws, ParseJson(PosAt(uri, 2, 18)), hj), "alias hover failed");
            Require(hj.s.find("type Score = i64") != string::npos, "unexpected alias hover: " + hj.s);

            JsonOut dj;
            Require(Definition(server.ws, ParseJson(PosAt(uri, 3, 16)), dj), "alias def failed");
            auto def = ParseJson(dj.s);
            Require(JsonInt(def.Get("range")->Get("start")->Get("line")) == 1, "alias def line wrong");

            JsonOut rj;
            Require(References(server.ws, ParseJson("{\"context\":{\"includeDeclaration\":true}," +
                                                    PosAt(uri, 2, 18).substr(1)), rj),
                    "alias references failed");
            Require(ParseJson(rj.s).arr.size() == 3, "expected 3 Score occurrences, got: " + rj.s);

            JsonOut renj;
            string renerr;
            Require(Rename(server.ws, ParseJson("{\"newName\":\"Points\"," + PosAt(uri, 2, 18).substr(1)),
                           renj, renerr),
                    "alias rename failed: " + renerr);

            // Hover on FunVal binder `v` at line 6 col 23 (`{ v => v + 1 }`).
            JsonOut bhj;
            Require(Hover(server.ws, ParseJson(PosAt(uri, 6, 23)), bhj), "binder hover failed");
            Require(bhj.s.find("v: i64") != string::npos, "unexpected binder hover: " + bhj.s);

            // Multiline `.` completion on `make_box(y)\n        .` at line 9 col 9.
            JsonOut mcj;
            Require(Completion(server.ws, ParseJson(PosAt(uri, 9, 9)), mcj), "multiline dot completion failed");
            Require(mcj.s.find("\"label\":\"val\"") != string::npos, "missing Box.val in multiline dot: " + mcj.s);

            // Generic slice UFCS completion on `xs.` at line 10 col 7 (`std::sort`, `std::reverse`).
            JsonOut scj;
            Require(Completion(server.ws, ParseJson(PosAt(uri, 10, 7)), scj), "slice UFCS completion failed");
            Require(scj.s.find("\"label\":\"sort\"") != string::npos &&
                    scj.s.find("\"label\":\"reverse\"") != string::npos,
                    "missing generic slice UFCS methods on xs.: " + scj.s);
        }
        // FirstDue/NextDue priority: an unanalyzed configured root must run
        // before an earlier open-file root (even with a later due time) and
        // prune the open-file root once analyzed.
        {
            auto dir = DirOf(CanonicalPath(argv[2]));
            auto modpath = dir + "prio_mod.goose";
            auto mainpath = dir + "prio_main.goose";
            const string modsrc = "fn helper(x: i64) -> i64 { return x + 1; }\n";
            const string mainsrc = "import prio_mod;\nfn main() { print(helper(1)); }\n";
            struct Cleanup {
                string a, b;
                ~Cleanup() { remove(a.c_str()); remove(b.c_str()); }
            } cleanup { modpath, mainpath };
            auto writefile = [](const string &path, const string &data) {
                FILE *f = fopen(path.c_str(), "wb");
                Require(f != nullptr, "cannot open " + path);
                auto wrote = fwrite(data.data(), 1, data.size(), f);
                fclose(f);
                Require(wrote == data.size(), "cannot write " + path);
            };
            writefile(modpath, modsrc);
            writefile(mainpath, mainsrc);
            Server server(ExePath(argv[0]), argv[1]);
            Handle(server, "initialize", "{\"capabilities\":{}}");
            Handle(server, "textDocument/didOpen",
                   DocumentParams(UriOfPath(CanonicalPath(modpath)), modsrc), false);
            JsonOut cfg;
            cfg.BeginObject();
            cfg.Key("settings");
            cfg.BeginObject();
            cfg.Key("goose");
            cfg.BeginObject();
            cfg.Key("entryFiles");
            cfg.BeginArray();
            cfg.Str(mainpath);
            cfg.EndArray();
            cfg.EndObject();
            cfg.EndObject();
            cfg.EndObject();
            Handle(server, "workspace/didChangeConfiguration", cfg.s, false);
            auto modroot = server.ws.FindRoot(PathKey(modpath));
            auto mainroot = server.ws.FindRoot(PathKey(mainpath));
            Require(modroot && mainroot && !modroot->configured && mainroot->configured,
                    "expected unconfigured mod root and configured main root");
            // Even when mainroot is due strictly later than modroot, FirstDue and
            // NextDue must both select the unanalyzed configured root.
            mainroot->due = modroot->due + chrono::milliseconds(100);
            Require(server.ws.FirstDue() == mainroot, "FirstDue did not prioritize unanalyzed configured root");
            Require(server.ws.NextDue() == mainroot->due, "NextDue did not align with FirstDue");
            server.ws.Settle();
            Require(server.ws.roots.size() == 1 && server.ws.FindRoot(PathKey(modpath)) == nullptr,
                    "configured root analysis did not prune open-file root");
            Require(mainroot->Reaches(PathKey(modpath)) && mainroot->analysis && !mainroot->dirty,
                    "configured root did not analyze and reach mod");
        }
        {
            // JsonReader bounds, truncated escapes, control bytes, embedded NULs, and RFC 8259 numbers.
            auto badjson = [](string_view s) {
                try {
                    ParseJson(s);
                    return false;
                } catch (const CompileError &) {
                    return true;
                }
            };
            Require(badjson(""), "empty JSON must fail");
            Require(badjson("\"abc\\"), "trailing backslash at end of string must fail");
            Require(badjson("\"\\u12"), "truncated \\u escape must fail");
            Require(badjson("\"a\nb\""), "raw newline in string must fail");
            Require(badjson(string_view("\"a\0b\"", 5)), "embedded NUL in string must fail");
            Require(badjson(string_view("123\0extra", 9)), "embedded NUL after value must fail");
            Require(badjson("NaN") && badjson("-Infinity") && badjson("-") && badjson("+1") &&
                        badjson("0x10") && badjson("-0x10") && badjson("01") && badjson("1.") &&
                        badjson("1e+"),
                    "non-JSON number forms must fail");
            auto ok = ParseJson("\"\\u0000\\uD83D\\uDE00\"");
            Require(ok.kind == Json::STRING && ok.str.size() == 5 && ok.str[0] == '\0',
                    "escaped \\u0000 and surrogate pair must decode");
            auto sliced = ParseJson(string_view("42500", 2));
            Require(sliced.kind == Json::NUMBER && sliced.num == 42.0,
                    "non-NUL-terminated string_view number must stop at end");
        }
        return failures ? 1 : 0;
    } catch (const exception &e) {
        fprintf(stderr, "lsp test failed: %s\n", e.what());
        return 1;
    }
}
