// Host test coordinator and its private compiler/JIT worker entry points.
#pragma once

#include "test_cache.h"
#include <fstream>

namespace goose {

namespace hosttest {

inline string Quote(string_view value) { string out; JsonQuote(out, value); return out; }
inline string Path(const filesystem::path &p) {
    auto s = p.generic_u8string();
    return string(reinterpret_cast<const char *>(s.data()), s.size());
}
inline string Read(const string &path, size_t limit) {
    string s;
    auto fail = [&]() -> CompileError { return { cat("cannot read ", path, " (missing, unreadable, or too large)") }; };
    if (!filesystem::is_regular_file(filesystem::symlink_status(path))) throw fail();
    unique_ptr<FILE, decltype(&fclose)> f(fopen(path.c_str(), "rb"), fclose);
    if (!f) throw fail();
    char buf[8192];
    for (size_t n; (n = fread(buf, 1, sizeof buf, f.get()));) {
        if (n > limit - s.size()) throw fail();
        s.append(buf, n);
    }
    if (ferror(f.get())) throw fail();
    return s;
}
inline Json ReadJson(const string &path, size_t limit = TEST_STREAM_LIMIT) {
    auto s = Read(path, limit);
    if (s.find('\0') != string::npos) throw CompileError { cat("NUL in ", path) };
    return ParseJson(s);
}
inline void Keys(const Json &obj, initializer_list<string_view> known) {
    if (obj.kind != Json::OBJECT) throw CompileError { "expected a JSON object" };
    set<string> seen;
    for (auto &[key, val] : obj.obj)
        if (find(known.begin(), known.end(), key) == known.end() || !seen.insert(key).second)
            throw CompileError { cat("unknown or duplicate key: ", key) };
}
inline string Field(const Json &obj, const char *key, bool required = false) {
    auto v = obj.Get(key);
    if (!v && !required) return {};
    if (!v || v->kind != Json::STRING || v->str.find('\0') != string::npos || (required && v->str.empty()))
        throw CompileError { cat("expected a string for ", key) };
    return v->str;
}
inline uint64_t Number(string_view s, uint64_t max, const string &what) {
    uint64_t n;
    auto r = from_chars(s.data(), s.data() + s.size(), n);
    if (r.ec != errc() || r.ptr != s.data() + s.size() || n > max)
        throw CompileError { cat("invalid ", what) };
    return n;
}
inline int Positive(const Json &obj, const char *key, bool required = false) {
    auto v = obj.Get(key);
    if (!v && !required) return 0;
    if (!v || v->kind != Json::NUMBER || v->num < 1 || v->num > INT32_MAX || floor(v->num) != v->num)
        throw CompileError { cat("expected a positive integer for ", key) };
    return (int)v->num;
}
inline void Write(const string &path, const string &text) {
    if (!WriteFileMakingDirs(path, text)) throw CompileError { cat("cannot write ", path) };
}
inline string Fingerprint(string_view text) {
    uint64_t hash = 14695981039346656037ull;
    for (unsigned char c : text) { hash ^= c; hash *= 1099511628211ull; }
    return to_string(hash);
}

struct Entry { string name; int line; SFunction *fn; };

inline bool ContextEntry(const SFunction *f, bool resolved) {
    if (f->params.size() != 1) return false;
    auto &p = f->params[0];
    if (!p.type || !IsPlainRef(p.type) || p.type->cq || p.defaultval || p.isvar) return false;
    auto t = p.type->ref->sub;
    if (t->cq) return false;
    if (resolved) return t->kind == TY_STRUCT && t->struc->st->qname == "testing::TestContext";
    return t->kind == TY_UNRESOLVED && (t->named->name == "TestContext" || t->named->name == "testing::TestContext");
}

inline vector<Entry> Entries(Ast &ast, bool resolved = false) {
    vector<Entry> out;
    auto main = ast.MainFunction();
    for (auto f : ast.functions) {
        if (f->line.fileidx != 0 || f->isnested || f->outer) continue;
        if (!f->name.starts_with("test_") && !f->name.starts_with("prop_") &&
            !f->name.starts_with("fuzz_") && !f->name.starts_with("bench_")) continue;
        if (f->name.size() == 5 || f->isthread || f->isextern || f->isexport || f->issimd ||
            f->IsGeneric() || f->has_rets || (!f->params.empty() && !ContextEntry(f, resolved)) || f->brokensig)
            throw CompileError { cat(f->qname, ": expected fn test_name() or fn test_name(ctx: TestContext&), without a return type") };
        out.push_back({ string(f->qname), f->line.line, f });
    }
    sort(out.begin(), out.end(), [](auto &a, auto &b) { return a.name < b.name; });
    if (!ast.LookupFunctions("::main", "").empty()) {
        if (!out.empty()) throw CompileError { "cannot mix main and named test entries" };
        if (!main) throw CompileError { "expected exactly one global fn main()" };
        out.push_back({ "main", main->line.line, main });
    }
    for (size_t i = 1; i < out.size(); i++)
        if (out[i].name == out[i - 1].name) throw CompileError { cat("overloaded test entry: ", out[i].name) };
    return out;
}

// Build static wrappers with the compiler's parser, not by rewriting source
// declarations. The original functions retain all locations and identities.
// Only checked declarations from the root can be selected for dispatch.
inline vector<SFunction *> AddLifecycle(Ast &ast, const vector<Entry> &entries, const string &root) {
    auto testing = ast.LookupStruct("testing::TestContext", "");
    vector<SFunction *> dispatch;
    string source;
    vector<pair<size_t, size_t>> wrapped;
    size_t serial = 0;
    for (auto &e : entries) {
        auto f = e.fn;
        dispatch.push_back(f);
        if (!testing || e.name == "main") continue;
        auto target = f->ns.empty() ? cat("::", f->name) : e.name;
        if (ast.LookupFunctions(target, "").size() != 1)
            throw CompileError { cat("ambiguous test declaration: ", e.name) };
        auto hook = [&](const char *name) {
            auto q = cat(f->ns.empty() ? "::" : cat(f->ns, "::"), name);
            auto &fs = ast.LookupFunctions(q, "");
            if (fs.empty()) return string("testing::no_hook");
            if (fs.size() != 1 || fs[0]->line.fileidx != 0 || fs[0]->IsGeneric() ||
                fs[0]->isextern || fs[0]->isthread || fs[0]->has_rets ||
                !ContextEntry(fs[0], false)) throw CompileError { cat("invalid test hook: ", q) };
            return q;
        };
        auto setup = hook("setup_test"), teardown = hook("teardown_test");
        auto name = cat("gs_test_dispatch_", serial++);
        while (!ast.LookupFunctions(name, "").empty()) name += '_';
        Append(source, "fn ", name, "() {\n    var ctx = testing::runner_context();\n",
               "    fn body(c: testing::TestContext&) { ", target,
               f->params.empty() ? "();" : "(c);", " }\n",
               "    var result = testing::run_case(ctx, ", setup, ", body, ", teardown, ");\n",
               "    testing::publish_case(result);\n}\n");
        wrapped.emplace_back(dispatch.size() - 1, serial - 1);
    }
    if (source.empty()) return dispatch;
    auto file = cat(root, ":dispatch");
    auto idx = (int)ast.sources.size();
    ast.sources.emplace_back(file, make_unique<string>(std::move(source)));
    ast.filepkg.push_back(0);
    Parser parser(ast, file, *ast.sources.back().second, idx);
    auto base = ast.topdecls.size();
    parser.ParseTop();
    if (!ast.errors.empty()) return {};
    for (auto [i, n] : wrapped) dispatch[i] = Is<FnDecl>(ast.topdecls[base + n])->sf;
    return dispatch;
}

enum class TestPhase { backend_setup, init, setup, body, teardown, finalization, none };
inline constexpr const char *PHASE_NAMES[] = { "backend_setup", "init", "setup", "body", "teardown", "finalization" };
static_assert(size(PHASE_NAMES) == static_cast<size_t>(TestPhase::none));

inline const char *PhaseName(TestPhase phase) {
    return phase == TestPhase::none ? "" : PHASE_NAMES[static_cast<size_t>(phase)];
}

struct ExpectedDiagnostic { string stage, file, message; int line, col; };
struct Expectation {
    vector<ExpectedDiagnostic> errors, warnings;
    string abort, input, cwd, streams[2];
    TestPhase phase = TestPhase::body;
    WorkerEnv env;
    bool abort_expected = false;
    map<string, Expectation> cases;
};

// Fixture paths are relative to the source, and never through links. This
// protects fixture selection; it does not restrict what programs can access.
inline string Fixture(const string &root, const string &value, bool directory = false, bool allow_new = false) {
    if (value.empty()) return {};
    filesystem::path rel(value), path(filesystem::path(root).parent_path());
    if (rel.has_root_path() || value.find('\\') != string::npos || value.find(':') != string::npos)
        throw CompileError { cat("fixture must be a relative path: ", value) };
    for (const auto &part : rel) {
        if (part == ".." || part.empty()) throw CompileError { cat("invalid fixture path: ", value) };
        if (part == ".") continue;
        path /= part;
        if (filesystem::is_symlink(filesystem::symlink_status(path)))
            throw CompileError { cat("fixture path traverses a link: ", value) };
    }
    auto st = filesystem::symlink_status(path);
    if (allow_new && st.type() == filesystem::file_type::not_found && filesystem::is_directory(path.parent_path()))
        return Path(path);
    if (!(directory ? filesystem::is_directory(st) : filesystem::is_regular_file(st)))
        throw CompileError { cat("missing or invalid fixture: ", value) };
    return Path(path);
}

inline void EnvEntry(WorkerEnv &env, const string &k, optional<string> v) {
    if (k.empty() || k.find_first_of("=\r\n") != string::npos || k.find('\0') != string::npos ||
        (v && v->find('\0') != string::npos)) throw CompileError { "invalid environment overlay" };
    env.insert_or_assign(k, std::move(v));
}
inline void DecodeEnv(const Json &obj, WorkerEnv &env) {
    if (obj.kind != Json::OBJECT) throw CompileError { "env must be an object" };
    set<string, WorkerEnvKeyLess> seen;
    for (auto &[k, v] : obj.obj) {
        if (!seen.insert(k).second || (v.kind != Json::STRING && v.kind != Json::NUL))
            throw CompileError { "env values must be strings or null, with unique keys" };
        EnvEntry(env, k, v.kind == Json::STRING ? optional<string>(v.str) : nullopt);
    }
}
inline string EncodeEnv(const WorkerEnv &env) {
    string out = "{";
    for (auto &[k, v] : env) Append(out, out.size() == 1 ? "" : ",", Quote(k), ':', v ? Quote(*v) : "null");
    return out + '}';
}

inline void CaseExpectation(Expectation &e, const Json &obj, const string &root, bool update, bool top) {
    if (top) Keys(obj, { "abort", "stdin", "cwd", "env", "stdout", "stderr", "cases" });
    else Keys(obj, { "abort", "stdin", "cwd", "env", "stdout", "stderr" });
    if (auto a = obj.Get("abort")) {
        e.abort_expected = a->kind != Json::NUL;
        if (e.abort_expected) {
            Keys(*a, { "message", "phase" });
            e.abort = Field(*a, "message", true);
            auto phase = a->Get("phase") ? Field(*a, "phase", true) : "body";
            auto found = find(begin(PHASE_NAMES), end(PHASE_NAMES), phase);
            if (found == end(PHASE_NAMES)) throw CompileError { "invalid abort phase" };
            e.phase = static_cast<TestPhase>(found - begin(PHASE_NAMES));
        }
    }
    if (obj.Get("stdin")) e.input = Fixture(root, Field(obj, "stdin"));
    if (obj.Get("cwd")) e.cwd = Fixture(root, Field(obj, "cwd"), true);
    if (obj.Get("stdout")) e.streams[0] = Fixture(root, Field(obj, "stdout"), false, update);
    if (obj.Get("stderr")) e.streams[1] = Fixture(root, Field(obj, "stderr"), false, update);
    if (auto env = obj.Get("env")) DecodeEnv(*env, e.env);
}

inline Expectation DecodeExpectation(const string &root, bool compile_fail, bool update, const Json &obj) {
    Expectation e;
    if (compile_fail) {
        Keys(obj, { "errors", "warnings" });
        auto parse = [&](const char *key, auto &out, bool required) {
            auto v = obj.Get(key);
            if (!v && !required) return;
            if (!v || v->kind != Json::ARRAY || (required && v->arr.empty()))
                throw CompileError { cat("expected diagnostic array for ", key) };
            for (auto &d : v->arr) {
                Keys(d, { "stage", "file", "line", "col", "message" });
                auto stage = Field(d, "stage", true);
                if (stage != "parse" && stage != "resolve" && stage != "typecheck")
                    throw CompileError { cat("invalid expected stage: ", stage) };
                auto file = Field(d, "file", true);
                filesystem::path rel(file);
                if (rel.has_root_path() || file.find_first_of("\\:") != string::npos ||
                    find(rel.begin(), rel.end(), filesystem::path("..")) != rel.end())
                    throw CompileError { "expected diagnostic file must be relative to the root directory" };
                out.push_back({ stage, Path((filesystem::path(root).parent_path() / rel).lexically_normal()),
                                Field(d, "message", true), Positive(d, "line", true), Positive(d, "col") });
            }
        };
        parse("errors", e.errors, true);
        parse("warnings", e.warnings, false);
    } else {
        CaseExpectation(e, obj, root, update, true);
        if (auto cases = obj.Get("cases")) {
            if (cases->kind != Json::OBJECT) throw CompileError { "cases must be an object" };
            auto base = e;
            for (auto &[name, conf] : cases->obj) {
                if (e.cases.count(name)) throw CompileError { cat("duplicate case configuration: ", name) };
                auto c = base;
                CaseExpectation(c, conf, root, update, false);
                e.cases.emplace(name, std::move(c));
            }
        }
    }
    return e;
}

inline Expectation LoadExpectation(const string &root, bool compile_fail, bool update, string &snapshot) {
    auto path = root.substr(0, root.size() - 6) + ".expect.json";
    std::error_code ec;
    auto st = filesystem::symlink_status(path, ec);
    if (st.type() == filesystem::file_type::not_found) {
        if (compile_fail) throw CompileError { cat("missing expectation: ", path) };
        return {};
    }
    if (ec || !filesystem::is_regular_file(st)) throw CompileError { cat("invalid expectation file: ", path) };
    auto text = Read(path, TEST_STREAM_LIMIT);
    if (text.find('\0') != string::npos) throw CompileError { cat("NUL in ", path) };
    auto result = DecodeExpectation(root, compile_fail, update, ParseJson(text));
    if (compile_fail) snapshot = std::move(text);
    return result;
}

struct Root {
    string path, id, fingerprint, syntax_error, scratch, expectation_snapshot;
    vector<string> build_inputs;
    vector<Entry> entries;
    Expectation expect;
    bool compile_fail = false;
    bool build_inputs_complete = false;
    const Expectation &Expected(size_t index) const {
        auto e = expect.cases.find(entries[index].name);
        return e == expect.cases.end() ? expect : e->second;
    }
};

inline vector<Root> Discover(const vector<string> &paths, const filesystem::path &cwd, bool update) {
    set<string> found;
    auto add = [&](const filesystem::path &p) {
        if (Path(p.filename()).ends_with("_test.goose")) found.insert(Path(filesystem::canonical(p)));
    };
    for (auto &name : paths) {
        auto p = filesystem::path(name);
        auto st = filesystem::symlink_status(p);
        if (filesystem::is_symlink(st)) continue;
        if (filesystem::is_regular_file(st)) { add(p); continue; }
        if (!filesystem::is_directory(st)) throw CompileError { cat("not a test path: ", name) };
        for (filesystem::recursive_directory_iterator it(p), end; it != end; ++it) {
            auto leaf = Path(it->path().filename());
            auto info = it->symlink_status();
            if (filesystem::is_symlink(info) || leaf.starts_with('.') || leaf == "build" ||
                leaf.starts_with("build-") || leaf == "dist" ||
                (leaf == "testdata" && filesystem::is_directory(info))) { it.disable_recursion_pending(); continue; }
            if (filesystem::is_regular_file(info)) add(it->path());
        }
    }
    vector<Root> out;
    for (auto &p : found) {
        Root r;
        r.path = p;
        auto relative = RelativeTo(p, Path(cwd));
        r.id = relative.starts_with("../") ? p : relative;
        r.compile_fail = p.ends_with("_compile_fail_test.goose");
        r.expect = LoadExpectation(p, r.compile_fail, update, r.expectation_snapshot);
        auto src = make_unique<string>();
        if (!LoadSource(p, *src)) throw CompileError { cat("cannot open file: ", p) };
        r.fingerprint = Fingerprint(*src);
        if (r.compile_fail) r.entries.push_back({ "compile_fail", 0, nullptr });
        else RunOnCompilerStack([&] {
            Ast ast;
            ast.sources.emplace_back(p, std::move(src));
            ast.filepkg.push_back(0);
            ast.packages.push_back(Package { PathStem(p), DirOf(p), false });
            ast.sink = [&](const Diagnostic &d) { if (!d.warning && r.syntax_error.empty()) r.syntax_error = d.text; };
            try {
                Parser parser(ast, p, *ast.sources[0].second, 0);
                parser.ParseTop();
                if (r.syntax_error.empty()) r.entries = Entries(ast);
            } catch (const CompileError &e) { r.syntax_error = e.msg; }
            if (r.entries.empty()) r.entries.push_back({ "<compile>", 0, nullptr });
            for (auto &e : r.entries) e.fn = nullptr;
            return 0;
        });
        if (r.syntax_error.empty()) for (auto &[name, conf] : r.expect.cases)
            if (none_of(r.entries.begin(), r.entries.end(), [&](auto &e) { return e.name == name; }))
                throw CompileError { cat("unknown case in ", p, ": ", name) };
        out.push_back(std::move(r));
    }
    return out;
}

struct Options {
    vector<string> paths, filters, excludes, includes;
    string backend = "jit", format = "text", input, cwd, stdlib, cc, coverage, coverage_format = "lcov";
    string color = "auto";
    filesystem::path json_report;
    WorkerEnv env;
    bool list = false, shuffle = false, failfast = false, fetch = false, native = false, bench = false;
    bool debug = false, verbose = false, sanitize = false, update = false;
    int jobs = 1, repeat = 1, opt = DEFAULTOPTLEVEL, warmup = 2, samples = 5, mutations = 0;
    string corpus, reduce;
    bool cache = false;
    string cache_dir, compiler_digest;
    uint64_t seed = 0;
    double coverage_min = 0;
    chrono::milliseconds timeout { 60000 }, build_timeout { 300000 };
};

inline Options ParseOptions(const vector<string> &args) {
    Options o;
    bool paths = false;
    for (size_t i = 0; i < args.size(); i++) {
        auto &a = args[i];
        auto val = [&]() -> const string & {
            if (i + 1 == args.size()) throw CompileError { cat("missing value for ", a) };
            return args[++i];
        };
        auto count = [&](uint64_t cap) {
            auto n = Number(val(), cap, a);
            if (!n) throw CompileError { cat(a, " must be positive") };
            return (int)n;
        };
        auto seconds = [&]() {
            auto &s = val();
            double n = 0;
            auto r = from_chars(s.data(), s.data() + s.size(), n);
            if (r.ec != errc() || r.ptr != s.data() + s.size() || !(n >= 0.001 && n <= 86400))
                throw CompileError { cat("invalid seconds for ", a) };
            return chrono::milliseconds((int64_t)(n * 1000));
        };
        if (paths || !a.starts_with('-')) o.paths.push_back(a);
        else if (a == "--") paths = true;
        else if (a == "--list") o.list = true;
        else if (a == "--filter") o.filters.push_back(val());
        else if (a == "--exclude") o.excludes.push_back(val());
        else if (a == "--backend") o.backend = val();
        else if (a == "--format") o.format = val();
        else if (a == "--json") {
            auto &path = val();
            if (path.empty() || path.starts_with('-')) throw CompileError { "--json takes a file path" };
            o.json_report = filesystem::absolute(path).lexically_normal();
        }
        else if (a == "--color") o.color = val();
        else if (a == "--jobs") o.jobs = count(64);
        else if (a == "--repeat") o.repeat = count(10000);
        else if (a == "--bench") o.bench = true;
        else if (a == "--warmup") o.warmup = (int)Number(val(), 10000, a);
        else if (a == "--samples") o.samples = count(10000);
        else if (a == "--corpus") o.corpus = AbsolutePath(val());
        else if (a == "--reduce") o.reduce = AbsolutePath(val());
        else if (a == "--mutations") o.mutations = (int)Number(val(), 1000, a);
        else if (a == "--timeout") o.timeout = seconds();
        else if (a == "--build-timeout") o.build_timeout = seconds();
        else if (a == "--seed") o.seed = Number(val(), UINT64_MAX, a);
        else if (a == "--replay") o.seed = Number(val(), UINT64_MAX, a);
        else if (a == "--coverage") o.coverage = AbsolutePath(val());
        else if (a == "--coverage-format") o.coverage_format = val();
        else if (a == "--coverage-min") {
            auto &s = val();
            auto r = from_chars(s.data(), s.data() + s.size(), o.coverage_min);
            if (r.ec != errc() || r.ptr != s.data() + s.size() || !(o.coverage_min >= 0 && o.coverage_min <= 100))
                throw CompileError { "--coverage-min takes a percent from 0 to 100" };
        }
        else if (a == "--shuffle") o.shuffle = true;
        else if (a == "--fail-fast") o.failfast = true;
        else if (a == "--stdin") o.input = AbsolutePath(val());
        else if (a == "--cwd") o.cwd = AbsolutePath(val());
        else if (a == "--stdlib") o.stdlib = AbsolutePath(val());
        else if (a == "--cc") o.cc = val();
        else if (a == "--include") o.includes.push_back(val());
        else if (a == "--env") {
            auto &s = val(); auto eq = s.find('=');
            if (eq == string::npos) throw CompileError { "--env takes key=value" };
            EnvEntry(o.env, s.substr(0, eq), s.substr(eq + 1));
        } else if (a == "--unset-env") EnvEntry(o.env, val(), nullopt);
        else if (a == "--allow-fetch") o.fetch = true;
        else if (a == "--cache") o.cache = true;
        else if (a == "--allow-native-build") o.native = true;
        else if (a == "--update-snapshots") o.update = true;
        else if (a == "--debug") o.debug = true;
        else if (a == "-v" || a == "--verbose") o.verbose = true;
        else if (a == "--native-sanitizers") o.sanitize = true;
        else if (a == "-O0" || a == "-O1" || a == "-O2") o.opt = a[2] - '0';
        else throw CompileError { cat("unknown test option: ", a) };
    }
    if (o.backend != "jit" && o.backend != "native") throw CompileError { "--backend takes jit or native" };
    if (o.format != "text" && o.format != "jsonl" && o.format != "junit") throw CompileError { "--format takes text, jsonl, or junit" };
    if (o.color != "auto" && o.color != "always" && o.color != "never") throw CompileError { "--color takes auto, always, or never" };
    if (o.list && !o.json_report.empty()) throw CompileError { "--json requires a test run, not --list" };
    if (!o.native && !o.includes.empty()) throw CompileError { "--include requires --allow-native-build" };
    if (o.sanitize && o.backend != "native") throw CompileError { "sanitizers require --backend native" };
    if (o.bench && o.backend != "native" && !o.list) throw CompileError { "--bench requires --backend native" };
    if (o.mutations && o.corpus.empty()) throw CompileError { "--mutations requires --corpus" };
    if (!o.reduce.empty() && (o.corpus.empty() || o.bench || o.update || !o.coverage.empty()))
        throw CompileError { "--reduce requires corpus regression without benchmarking, snapshot updates, or coverage" };
    if (o.coverage_format != "lcov" && o.coverage_format != "json") throw CompileError { "invalid coverage format" };
    if (o.coverage_min && o.coverage.empty()) throw CompileError { "--coverage-min requires --coverage" };
    if (o.paths.empty()) o.paths.push_back(".");
    return o;
}

inline string ListJson(const vector<string> &items) {
    string s = "[";
    for (auto &v : items) Append(s, s.size() == 1 ? "" : ",", Quote(v));
    return s + ']';
}
inline string BuildRequest(const Root &r, const Options &o, size_t capture) {
    return cat("{\"root\":", Quote(r.path), ",\"fingerprint\":", Quote(r.fingerprint),
               ",\"backend\":", Quote(o.backend), ",\"stdlib\":", Quote(o.stdlib), ",\"cc\":", Quote(o.cc),
               ",\"includes\":", ListJson(o.includes), ",\"opt\":", o.opt,
               ",\"debug\":", o.debug, ",\"verbose\":", o.verbose, ",\"native\":", o.native,
               ",\"fetch\":", o.fetch, ",\"sanitize\":", o.sanitize,
               ",\"coverage\":", !o.coverage.empty(),
               ",\"capture\":", capture,
               ",\"cache_dir\":", Quote(o.cache_dir), ",\"compiler_digest\":", Quote(o.compiler_digest),
               ",\"compile_fail\":", r.compile_fail, "}");
}

inline constexpr size_t CACHE_ARTIFACT_LIMIT = 16 * 1024 * 1024;

inline string CacheKey(const Ast &ast, const Json &opt) {
    // Imports are freshly resolved even on a hit, including shadowing by
    // newly added files. Only the root and standard library are eligible.
    if (ast.packages.front().hassidecar ||
        any_of(ast.packages.begin() + 1, ast.packages.end(), [](auto &p) { return !p.stdlib; })) return {};
    CacheDigest d;
    d.Field("goose-test/pure-jit/v1");
    d.Field(Field(opt, "compiler_digest", true));
    d.Field(to_string((int)opt.Get("opt")->num));
    d.Field(opt.Get("debug")->b ? "debug" : "release");
    for (auto &[file, text] : ast.sources) { d.Field(file); d.Field(*text); }
    return d.Finish();
}

inline string ReadCachedC(const string &dir, const string &key) {
    try {
        auto blob = Read(cat(dir, '/', key, ".c-cache"), CACHE_ARTIFACT_LIMIT + 65);
        if (blob.size() <= 65 || blob[64] != '\n') return {};
        CacheDigest d;
        d.Field(key);
        d.Feed(string_view(blob).substr(65));
        if (blob.compare(0, 64, d.Finish()) != 0) return {};
        return blob.substr(65);
    } catch (const CompileError &) { return {}; }
      catch (const filesystem::filesystem_error &) { return {}; }
}

inline void StageCachedC(const string &path, const string &key, const string &program) {
    if (program.size() > CACHE_ARTIFACT_LIMIT) return;
    CacheDigest d;
    d.Field(key);
    d.Feed(program);
    Write(path, cat(d.Finish(), '\n', program));
}

inline string NativeExe(const string &dir) {
    #ifdef _WIN32
        return dir + "/program.exe";
    #else
        return dir + "/program";
    #endif
}

inline bool DiagnosticsMatch(const vector<ExpectedDiagnostic> &expected, const vector<Diagnostic> &found,
                             const Ast &ast, bool warning) {
    vector<size_t> actual;
    for (size_t i = 0; i < found.size(); i++) if (found[i].warning == warning) actual.push_back(i);
    if (actual.size() != expected.size()) return false;

    // Each diagnostic can satisfy only one expectation, even when patterns overlap.
    vector<vector<size_t>> candidates(expected.size());
    for (size_t j = 0; j < actual.size(); j++) {
        auto &d = found[actual[j]];
        auto &loc = d.where;
        if (d.origin != DiagOrigin::source || loc.fileidx < 0 || loc.fileidx >= (int)ast.sources.size()) return false;
        auto file = Path(filesystem::path(ast.sources[loc.fileidx].first).lexically_normal());
        for (size_t i = 0; i < expected.size(); i++) {
            auto &e = expected[i];
            if (e.stage == DiagStageName(d.stage) && e.file == file && e.line == loc.line &&
                (!e.col || e.col == loc.col) && d.message.find(e.message) != string::npos)
                candidates[i].push_back(j);
        }
    }
    vector<int> owner(actual.size(), -1);
    function<bool(size_t, vector<bool> &)> assign = [&](size_t i, vector<bool> &seen) {
        for (auto j : candidates[i]) {
            if (seen[j]) continue;
            seen[j] = true;
            if (owner[j] < 0 || assign((size_t)owner[j], seen)) { owner[j] = (int)i; return true; }
        }
        return false;
    };
    for (size_t i = 0; i < expected.size(); i++) {
        vector<bool> seen(actual.size());
        if (!assign(i, seen)) return false;
    }
    return true;
}

enum class ResultStatus {
    not_run, ready, build_ready, compiled, compile_error, diagnostic_mismatch, native_build_disabled,
    backend_unsupported, build_error, interrupted, build_timeout, timeout, infra_error, sanitizer_error,
    crash, backend_error, missing_completion, invalid_completion, abort_mismatch, abort, early_exit,
    runtime_error, failed, output_mismatch, skipped, passed, warmup, coverage_failure, count
};
inline constexpr const char *RESULT_STATUS_NAMES[] = {
    "not_run", "ready", "build_ready", "compiled", "compile_error", "diagnostic_mismatch", "native_build_disabled",
    "backend_unsupported", "build_error", "interrupted", "build_timeout", "timeout", "infra_error", "sanitizer_error",
    "crash", "backend_error", "missing_completion", "invalid_completion", "abort_mismatch", "abort", "early_exit",
    "runtime_error", "failed", "output_mismatch", "skipped", "passed", "warmup", "coverage_failure"
};
static_assert(size(RESULT_STATUS_NAMES) == static_cast<size_t>(ResultStatus::count));

inline const char *StatusName(ResultStatus status) { return RESULT_STATUS_NAMES[static_cast<size_t>(status)]; }

// Build workers only send these states. Other statuses are assigned by the coordinator.
inline ResultStatus ReadBuildStatus(const string &name) {
    for (auto status : { ResultStatus::ready, ResultStatus::compile_error, ResultStatus::build_error,
                         ResultStatus::diagnostic_mismatch, ResultStatus::native_build_disabled,
                         ResultStatus::backend_unsupported, ResultStatus::infra_error, ResultStatus::passed })
        if (name == StatusName(status)) return status;
    throw CompileError { cat("invalid build worker status: ", name) };
}

inline int BuildWorker(const string &exe, const string &request) {
    ProgressPlain();
    auto dir = DirOf(request);
    auto opt = ReadJson(request);
    auto capture = min(2 * TEST_STREAM_LIMIT, (size_t)opt.Get("capture")->num);
    BoundToolOutput(capture / 2);
    auto get = [&](const char *k) { return Field(opt, k); };
    auto flag = [&](const char *k) { auto v = opt.Get(k); return v && v->b; };
    auto filename = get("root");
    auto jit = get("backend") == "jit";
    auto negative = flag("compile_fail");
    package_nofetch = !flag("fetch");
    package_fetch_scratch = dir;
    Ast ast;
    ast.compact_errors = true;
    vector<Diagnostic> found;
    size_t retained = 0;
    bool lost = false;
    constexpr size_t diagnostic_count_limit = 1024;
    constexpr size_t diagnostic_bytes_limit = 4 * 1024 * 1024;
    vector<Diagnostic> matching;
    size_t matching_bytes = 0;
    bool match_limit = false;
    ast.sink = [&](const Diagnostic &d) {
        if (negative && !match_limit) {
            auto bytes = sizeof(Diagnostic) + d.message.size();
            match_limit = matching.size() == diagnostic_count_limit || bytes > diagnostic_bytes_limit - matching_bytes;
            if (!match_limit) {
                matching_bytes += bytes;
                Diagnostic compact;
                compact.warning = d.warning;
                compact.where = d.where;
                compact.message = d.message;
                compact.stage = d.stage;
                compact.origin = d.origin;
                matching.push_back(std::move(compact));
            }
        }
        auto bytes = d.message.size() + d.text.size() + 1024;
        for (auto &r : d.related) bytes += r.message.size() + 512;
        if (bytes > capture / 2 - retained) lost = true;
        else { retained += bytes; found.push_back(d); }
    };
    vector<int> nativepkgs;
    vector<string> builtins, libraries;
    auto status = ResultStatus::compile_error;
    string detail, program, cache_key;
    auto cache_dir = get("cache_dir");
    vector<string> build_inputs;
    bool cache_hit = false;
    auto started = chrono::steady_clock::now();
    int64_t goose_ms = 0, native_link_us = 0;
    try {
        RunOnCompilerStack([&] {
            string source;
            if (!LoadSource(filename, source)) throw CompileError { cat("cannot open file: ", filename), {}, DiagStage::parse, DiagOrigin::input_io };
            if (Fingerprint(source) != get("fingerprint")) {
                status = ResultStatus::infra_error; detail = "root changed since discovery"; return 1;
            }
            ParseProgram(ast, filename, StdlibDirs(get("stdlib"), exe), DirOf(exe),
                         [&](const string &p) -> const string * { return p == filename ? &source : nullptr; });
            if (!ast.errors.empty()) return 1;
            vector<string> includes;
            for (auto &v : opt.Arr("includes")) includes.push_back(FileExists(v.str) ? ForwardSlashes(AbsolutePath(v.str)) : v.str);
            for (auto &p : ast.packages) {
                if (p.builtin < 0 && !flag("native") && (!p.cheaders.empty() || !p.csources.empty() || !p.cmake_target.empty())) {
                    status = ResultStatus::native_build_disabled;
                    detail = "C sources, headers, and package builds require --allow-native-build";
                    return 1;
                }
                includes.insert(includes.end(), p.cheaders.begin(), p.cheaders.end());
            }
            vector<Entry> entries;
            if (!negative) {
                entries = Entries(ast);
                ast.test_entries = AddLifecycle(ast, entries, filename);
                if (!ast.errors.empty()) return 1;
                if (ast.test_entries->empty()) throw CompileError { "no test entries in root" };
                if (!jit) for (size_t i = 0; i < entries.size(); i++)
                    if (entries[i].fn->name.starts_with("bench_")) ast.test_benchmarks.insert((*ast.test_entries)[i]);
            }
            ResolveTypeNames(ast);
            if (!ast.errors.empty()) return 1;
            if (!negative) Entries(ast, true);
            if (!cache_dir.empty() && found.empty() && !lost) {
                cache_key = CacheKey(ast, opt);
                if (!cache_key.empty()) {
                    program = ReadCachedC(cache_dir, cache_key);
                    if (!program.empty()) {
                        cache_hit = true;
                        status = ResultStatus::ready;
                        return 0;
                    }
                }
            }
            TypeCheckProgram(ast, false, negative);
            if (!ast.errors.empty()) return 1;
            for (auto &e : entries) for (auto spec : e.fn->specs) {
                if (spec->rets.empty()) continue;
                Diagnostic d;
                d.where = LocOf(e.fn->line); d.stage = DiagStage::typecheck; d.origin = DiagOrigin::source;
                d.message = "a test entry must return nothing";
                ast.Report(std::move(d));
                return 1;
            }
            if (negative) { status = ResultStatus::compiled; return 0; }
            auto level = (int)opt.Get("opt")->num;
            if (flag("coverage")) ast.coverage_file = 0;  // ParseProgram registers the root first.
            Optimizer optimizer(ast, level);
            if (ast.coverage_file) {
                auto count = ast.coverage_lines.size() + ast.coverage_functions.size();
                if (count > 65536) throw CompileError { "coverage manifest exceeds 65536 items" };
                string manifest = "[";
                auto item = [&](int id, int file, int line, string_view name) {
                    Append(manifest, manifest.size() == 1 ? "" : ",", "{\"id\":", id, ",\"file\":",
                           Quote(ast.sources[file].first), ",\"line\":", line, ",\"function\":", Quote(name), '}');
                };
                for (auto &[l, id] : ast.coverage_lines) item(id, l.first, l.second, "");
                for (auto &[f, id] : ast.coverage_functions)
                    item(id + (int)ast.coverage_lines.size(), f->line.fileidx, f->line.line, f->qname);
                Write(dir + "coverage.json", manifest + ']');
            }
            BCE bce(ast);
            bce.RunAll();
            if (!bce.checkfreefails.empty()) throw bce.CheckfreeError();
            auto ext = RuntimeSections({ "runtime_ext.h" });
            CodeGen cg(ast, ext, includes, false, false, false, StackConfigOf({}).maxstacks, false);
            if (jit && cg.usesthreads) {
                status = ResultStatus::backend_unsupported;
                detail = "JIT cannot place thread-local storage; use --backend native";
                return 1;
            }
            nativepkgs = NativePackagesUsed(ast, cg.usedexterns);
            // Embeds can read extra paths (including shader includes); only
            // write a reusable artifact if the resolved Goose closure suffices.
            if (!ast.shaders.empty() || !nativepkgs.empty() || !found.empty() || lost) cache_key.clear();
            program = cg.predefs;
            if (flag("debug")) program += "#define GS_DEBUG 1\n";
            program += jit ? "#define GS_SEPARATE_RUNTIME 1\n" : "#define GS_NATIVE_TEST_WORKER 1\n";
            AppendProgramRuntime(program, jit ? ProgramRuntime::jit : ProgramRuntime::standalone, cg.head, cg.result);
            if (!jit && flag("sanitize")) program += R"C(
/* Clang calls these on an actual report, even if its text is redirected. */
static __attribute__((no_sanitize("address", "undefined"))) void gs_mark_sanitizer(void) {
#ifdef _WIN32
    wchar_t path[4096];
    DWORD n = GetEnvironmentVariableW(L"GOOSE_TEST_SANITIZER_FILE", path, 4096);
    if (!n || n >= 4096) return;
    FILE *f = _wfopen(path, L"wb");
#else
    const char *path = getenv("GOOSE_TEST_SANITIZER_FILE");
    if (!path) return;
    FILE *f = fopen(path, "wb");
#endif
    if (f) fclose(f);
}
void __asan_on_error(void) { gs_mark_sanitizer(); }
void __ubsan_on_report(void) { gs_mark_sanitizer(); }
)C";
            status = ResultStatus::ready;
            return 0;
        });
        goose_ms = chrono::duration_cast<chrono::milliseconds>(chrono::steady_clock::now() - started).count();
        if (status == ResultStatus::ready) {
            BuildOptions bo;
            bo.debug = flag("debug"); bo.verbose = flag("verbose"); bo.standalone = true;
            bo.sanitize = flag("sanitize"); bo.scratch = dir; bo.exe = NativeExe(dir);
            bo.test_worker = true;
            auto cc = bo.sanitize ? "clang" : get("cc");
            auto needs_tool = !jit || any_of(nativepkgs.begin(), nativepkgs.end(), [&](int p) { return ast.packages[p].builtin < 0; });
            Toolchain tc;
            string why;
            status = ResultStatus::build_error;
            if (needs_tool && !FindToolchain(cc, tc, why)) detail = why;
            else {
                Builder b { tc, bo, stderr };
                vector<string> rsps;
                bool ok = true;
                for (auto pkg : nativepkgs) {
                    auto &p = ast.packages[pkg];
                    if (p.builtin >= 0) {
                        if (jit) builtins.push_back(to_string(p.builtin));
                        else rsps.push_back(BuiltinPackageLinkFile(builtin_packages[p.builtin], tc.style, DirOf(exe)));
                    } else {
                        NativeBuild nb;
                        if (!BuildNativePart(ast, pkg, filename, b, jit, nb)) { ok = false; break; }
                        if (jit) libraries.push_back(nb.jitlib);
                        else rsps.push_back(nb.rsp);
                    }
                }
                if (ok) {
                    auto cfile = dir + "program.c";
                    Write(cfile, program);
                    if (jit) {
                        Write(dir + "artifact.json", cat("{\"root\":", Quote(filename), ",\"builtins\":", ListJson(builtins),
                                                         ",\"libraries\":", ListJson(libraries), "}"));
                    } else {
                        auto link_started = chrono::steady_clock::now();
                        ok = BuildExecutable(filename, cfile, dir, tc, bo, stderr, rsps, "") == 0;
                        native_link_us = chrono::duration_cast<chrono::microseconds>(chrono::steady_clock::now() - link_started).count();
                    }
                }
                if (ok) status = ResultStatus::ready;
                if (ok && !cache_hit && !cache_key.empty()) {
                    try { StageCachedC(dir + "program.cache", cache_key, program); }
                    catch (const CompileError &) { cache_key.clear(); }
                }
            }
        }
    } catch (const CompileError &e) {
        if (e.diags.empty()) ast.sink(UnlocatedDiagnostic(e));
        else for (auto &d : e.diags) ast.sink(d);
    }
    auto ms = chrono::duration_cast<chrono::milliseconds>(chrono::steady_clock::now() - started).count();
    if (negative) {
        auto expected = DecodeExpectation(filename, true, false, ReadJson(dir + "expected.json"));
        if (match_limit || expected.errors.size() + expected.warnings.size() > diagnostic_count_limit) {
            status = ResultStatus::infra_error;
            detail = "compile-failure diagnostic matching limit exceeded";
        } else if (status == ResultStatus::compile_error && DiagnosticsMatch(expected.errors, matching, ast, false) &&
                   DiagnosticsMatch(expected.warnings, matching, ast, true)) {
            status = ResultStatus::passed;
            found.clear();
        } else {
            if (!detail.empty()) detail += '\n';
            detail += "compile-failure expectation did not match";
            if (status == ResultStatus::compiled || status == ResultStatus::compile_error) status = ResultStatus::diagnostic_mismatch;
        }
    }
    for (auto &[file, source] : ast.sources)
        if (file != cat(filename, ":dispatch")) build_inputs.push_back(file);
    for (auto &p : ast.packages) {
        if (!p.sidecar.empty()) build_inputs.push_back(p.sidecar);
        build_inputs.insert(build_inputs.end(), p.csources.begin(), p.csources.end());
        build_inputs.insert(build_inputs.end(), p.cheaders.begin(), p.cheaders.end());
        if (!p.cmake_target.empty()) build_inputs.push_back(cat(p.root, "/CMakeLists.txt"));
    }
    for (auto &[key, blob] : ast.shaders)
        if (key.starts_with("file\n")) build_inputs.push_back(key.substr(5));
        else if (key.find('\n') == string::npos) build_inputs.push_back(key);
    build_inputs.insert(build_inputs.end(), ast.shader_includes.begin(), ast.shader_includes.end());
    Write(dir + "inputs.json", ListJson(build_inputs));
    auto display = DiagnosticsJson(found, &ast);
    while (display.size() > 2 * TEST_STREAM_LIMIT) {
        found.resize(found.size() / 2);
        display = DiagnosticsJson(found, &ast);
        lost = true;
    }
    Write(dir + "build.json", cat("{\"status\":", Quote(StatusName(status)), ",\"detail\":", Quote(detail),
          ",\"truncated\":", lost, ",\"goose_ms\":", goose_ms, ",\"backend_ms\":", max(int64_t(0), ms - goose_ms),
          ",\"native_link_us\":", native_link_us,
          ",\"cache_hit\":", cache_hit, ",\"cache_key\":", Quote(cache_key),
          ",\"diagnostics\":", display, "}"));
    return 0;
}

inline int JitWorker(const string &exe, const string &artifact, vector<string> args) {
    auto a = ReadJson(artifact);
    auto casefile = ReadJson(args.at(0));
    BoundToolOutput((size_t)Number(Field(casefile, "capture", true), TEST_STREAM_LIMIT, "capture budget"));
    args.erase(args.begin());
    vector<pair<string, const void *>> symbols;
    for (auto &id : a.Arr("builtins")) {
        auto i = Number(id.str, sizeof builtin_packages / sizeof *builtin_packages - 2, "builtin index");
        if (auto table = builtin_packages[i].symbols)
            for (auto e = table(); e->name; e++) symbols.emplace_back(e->name, e->addr);
    }
    for (auto &lib : a.Arr("libraries")) {
        string why;
        if (!LoadSharedSymbols(lib.str, symbols, why)) throw CompileError { cat("cannot load package library: ", why) };
    }
    auto src = Read(DirOf(artifact) + "program.c", string().max_size());
    TCCState *jit = nullptr;
    auto started = chrono::steady_clock::now();
    RunOnCompilerStack([&] { jit = CompileJit(src, JitLibPath(DirOf(exe)), symbols); return 0; });
    auto us = chrono::duration_cast<chrono::microseconds>(chrono::steady_clock::now() - started).count();
    Write(args.at(1) + ".jit", to_string(us));
    WorkerEnv env;
    if (auto e = casefile.Get("env")) DecodeEnv(*e, env);
    auto cwd = Field(casefile, "cwd");
    std::error_code ec;
    if (!cwd.empty()) filesystem::current_path(filesystem::path(cwd), ec);
    if (ec || !ApplyWorkerEnvironment(env)) {
        tcc_delete(jit);
        Write(args.at(1) + ".setup-error", "cannot apply case cwd or environment");
        return 2;
    }
    return RunJit(jit, Field(a, "root", true), args);
}

inline size_t TakeCapture(atomic<size_t> &budget, size_t want) {
    auto left = budget.load(memory_order_relaxed);
    size_t take;
    do { take = min(left, want); } while (!budget.compare_exchange_weak(left, left - take, memory_order_relaxed));
    return take;
}

// While the child retains diagnostics, hold that share outside the parent's
// capture budget. Unused reservations are returned when the child exits.
struct CaptureReservation {
    atomic<size_t> &budget;
    size_t bytes;
    CaptureReservation(atomic<size_t> &b, size_t want) : budget(b), bytes(TakeCapture(b, want)) {}
    ~CaptureReservation() { Release(); }
    void Release() { budget.fetch_add(exchange(bytes, 0), memory_order_relaxed); }
};

struct Capture {
    string retained, tail;
    uint64_t total = 0;
    optional<uint64_t> mismatch;
    unique_ptr<FILE, decltype(&fclose)> expected { nullptr, fclose };
    unique_ptr<FILE, decltype(&fclose)> snapshot { nullptr, fclose };
    bool sanitizer = false;
    bool compare_error = false;

    void Consume(string_view bytes, atomic<size_t> &budget, bool scan) {
        if (snapshot && (total + bytes.size() > TEST_RETAIN_LIMIT ||
            fwrite(bytes.data(), 1, bytes.size(), snapshot.get()) != bytes.size())) compare_error = true;
        if (expected && !mismatch) {
            char buf[16384];
            auto n = fread(buf, 1, bytes.size(), expected.get());
            if (ferror(expected.get())) compare_error = true;
            size_t i = 0;
            while (i < n && buf[i] == bytes[i]) i++;
            if (i < bytes.size()) mismatch = total + i;
        }
        if (scan && !sanitizer) {
            auto s = tail + string(bytes);
            sanitizer = s.find("ERROR: AddressSanitizer:") != string::npos ||
                        s.find("UndefinedBehaviorSanitizer:") != string::npos ||
                        s.find("LeakSanitizer:") != string::npos ||
                        s.find("AddressSanitizer:DEADLYSIGNAL") != string::npos;
            tail = s.substr(s.size() - min<size_t>(s.size(), 64));
        }
        total += bytes.size();
        auto want = min(bytes.size(), TEST_STREAM_LIMIT - retained.size());
        auto keep = TakeCapture(budget, want);
        retained.append(bytes.substr(0, keep));
    }
    void Finish() {
        if (!expected || mismatch) return;
        if (fgetc(expected.get()) != EOF) mismatch = total;
        if (ferror(expected.get())) compare_error = true;
    }
};

enum class TerminalKind { none, complete, abort, exit, panic };
inline const char *TerminalKindName(TerminalKind kind) {
    static constexpr const char *names[] = { "", "complete", "abort", "exit", "panic" };
    return names[static_cast<size_t>(kind)];
}

struct Result {
    string id, detail;
    ResultStatus status = ResultStatus::not_run;
    TestPhase phase = TestPhase::none;
    TerminalKind terminal_kind = TerminalKind::none;
    int attempt = 0;
    int64_t ms = 0;
    int64_t goose_ms = 0, backend_ms = 0;
    uint64_t tinycc_us = 0, native_link_us = 0;
    bool cache_hit = false;
    int64_t body_ns = 0;
    uint64_t seed = 0;
    string corpus;
    string input_path;
    string hits_path;
    string snapshot_path[2], snapshot_target[2];
    WorkerResult worker;
    Capture output[2];
    bool Pass() const { return status == ResultStatus::passed || status == ResultStatus::skipped; }
};

inline WorkerResult CaptureWorker(const vector<string> &args, const WorkerOptions &opts,
                                  Result &r, atomic<size_t> &budget, bool scan) {
    auto start = chrono::steady_clock::now();
    auto code = RunWorker(args, opts, [&](int stream, string_view bytes) { r.output[stream].Consume(bytes, budget, scan); });
    r.ms = chrono::duration_cast<chrono::milliseconds>(chrono::steady_clock::now() - start).count();
    for (auto &s : r.output) s.Finish();
    return code;
}

inline bool WorkerFailure(Result &r, bool build, bool sanitize) {
    if (r.worker.state == WorkerResult::interrupted) r.status = ResultStatus::interrupted;
    else if (r.worker.state == WorkerResult::timed_out) r.status = build ? ResultStatus::build_timeout : ResultStatus::timeout;
    else if (r.worker.state == WorkerResult::failed_to_start) { r.status = ResultStatus::infra_error; r.detail = r.worker.error; }
    else if (sanitize && r.worker.status && r.output[1].sanitizer) r.status = ResultStatus::sanitizer_error;
    else if (r.worker.state == WorkerResult::crashed) r.status = build ? ResultStatus::infra_error : ResultStatus::crash;
    else return false;
    return true;
}

inline void Build(const string &exe, Root &root, const Options &o, const string &cwd,
                  Result &r, atomic<size_t> &budget) {
    auto request = root.scratch + "/request.json";
    if (root.compile_fail) Write(root.scratch + "/expected.json", root.expectation_snapshot);
    CaptureReservation reservation(budget, 2 * TEST_STREAM_LIMIT);
    Write(request, BuildRequest(root, o, reservation.bytes));
    WorkerOptions wo;
    wo.cwd = cwd; wo.timeout = o.build_timeout;
    r.worker = CaptureWorker({ exe, "--test-build-worker", request }, wo, r, budget, o.sanitize);
    reservation.Release();
    if (WorkerFailure(r, true, o.sanitize)) return;
    if (r.worker.status) { r.status = ResultStatus::infra_error; r.detail = "build worker did not finish"; return; }
    auto inputs = ReadJson(root.scratch + "/inputs.json", 16 * TEST_STREAM_LIMIT);
    for (auto &path : inputs.arr) root.build_inputs.push_back(std::move(path.str));
    root.build_inputs_complete = true;
    auto outcome = ReadJson(root.scratch + "/build.json", 4 * TEST_STREAM_LIMIT);
    r.status = ReadBuildStatus(Field(outcome, "status", true));
    r.goose_ms = (int64_t)outcome.Get("goose_ms")->num;
    r.backend_ms = (int64_t)outcome.Get("backend_ms")->num;
    r.native_link_us = (uint64_t)outcome.Get("native_link_us")->num;
    r.cache_hit = outcome.Get("cache_hit")->b;
    r.detail = Field(outcome, "detail");
    auto &diags = outcome.Arr("diagnostics");
    for (auto &d : diags) {
        auto msg = cat(d.Str("stage"), '/', d.Str("origin"), ": ", d.Str("text"), '\n');
        for (size_t i = 0; i < msg.size(); i += 16384)
            r.output[1].Consume(string_view(msg).substr(i, 16384), budget, false);
    }
    if (r.status == ResultStatus::ready) {
        r.status = ResultStatus::build_ready;
        auto key = Field(outcome, "cache_key");
        auto staging = root.scratch + "/program.cache";
        if (!r.cache_hit && key.size() == 64 && key.find_first_not_of("0123456789abcdef") == string::npos &&
            FileExists(staging) && !WorkerInterrupted()) {
            std::error_code ec;
            auto target = cat(o.cache_dir, '/', key, ".c-cache");
            ec = RenamePath(staging, target);
            if (ec == std::errc::cross_device_link) {
                // Temporary sibling for atomic publication across filesystems.
                auto tmp = cat(target, '.', filesystem::path(root.scratch).parent_path().filename().string(), ".tmp");
                if (filesystem::copy_file(staging, tmp, ec)) {
                    if (!WorkerInterrupted()) RenamePath(tmp, target);
                    filesystem::remove(tmp, ec);
                }
            }
        }
    }
}

struct Terminal {
    TerminalKind kind;
    TestPhase phase;
    int code, line;
    string file, message;
};
inline optional<Terminal> ReadTerminal(const string &path) {
    try {
        auto s = Read(path, 8400);
        auto nl = s.find('\n');
        if (nl == string::npos || nl >= 100 || !s.starts_with("GST1 ")) return nullopt;
        Terminal t {};
        int nums[6];
        const char *p = s.data() + 5, *e = s.data() + nl;
        for (size_t i = 0; i < 6; i++) {
            auto n = from_chars(p, e, nums[i]);
            if (n.ec != errc() || (i == 5 ? n.ptr != e : n.ptr == e || *n.ptr != ' ')) return nullopt;
            p = n.ptr + 1;
        }
        if (nums[0] <= static_cast<int>(TerminalKind::none) || nums[0] > static_cast<int>(TerminalKind::panic) ||
            nums[1] < 0 || nums[1] >= static_cast<int>(TestPhase::none) ||
            nums[4] < 0 || nums[4] > 4096 || nums[5] < 0 || nums[5] > 4096 ||
            s.size() != nl + 1 + nums[4] + nums[5]) return nullopt;
        return Terminal { static_cast<TerminalKind>(nums[0]), static_cast<TestPhase>(nums[1]),
                          nums[2], nums[3], s.substr(nl + 1, nums[4]),
                          s.substr(nl + 1 + nums[4], nums[5]) };
    } catch (const CompileError &) { return nullopt; }
}

inline uint64_t Random(uint64_t &state);

inline void Attempt(const string &exe, const Root &root, size_t index, const Options &o,
                    const string &build_cwd, Result &r, atomic<size_t> &budget, size_t ordinal,
                    const string &corpus = "", int mutation = 0) {
    auto dir = cat(root.scratch, "/case-", ordinal);
    filesystem::create_directory(dir);
    auto control = dir + "/terminal";
    auto resource = Path(filesystem::path(root.path).parent_path()) + '/';
    WorkerOptions wo;
    auto &expected = root.Expected(index);
    wo.cwd = o.cwd.empty() ? (expected.cwd.empty() ? build_cwd : expected.cwd) : o.cwd;
    wo.input = o.input.empty() ? expected.input : o.input;
    wo.env = expected.env;
    for (auto &[k, v] : o.env) wo.env.insert_or_assign(k, v);
    wo.timeout = o.timeout;
    if (o.sanitize) wo.env["GOOSE_TEST_SANITIZER_FILE"] = control + ".sanitizer";
    vector<string> args;
    CaptureReservation reservation(budget, o.backend == "jit" ? TEST_STREAM_LIMIT : 0);
    if (o.backend == "native") args.push_back(NativeExe(root.scratch));
    else {
        auto casefile = dir + "/case.json";
        Write(casefile, cat("{\"cwd\":", Quote(wo.cwd), ",\"env\":", EncodeEnv(wo.env),
                            ",\"capture\":", Quote(to_string(reservation.bytes)), "}"));
        args = { exe, "--test-jit-worker", root.scratch + "/artifact.json", casefile };
        wo.cwd = build_cwd; wo.env.clear();
    }
    for (auto &a : { to_string(index), control, resource }) args.push_back(a);
    auto name = string_view(root.entries[index].name);
    name.remove_prefix(name.rfind("::") == string_view::npos ? 0 : name.rfind("::") + 2);
    if (name.starts_with("bench_") && o.backend != "native") {
        r.status = ResultStatus::backend_unsupported; r.detail = "benchmarks require --backend native"; return;
    }
    r.seed = o.seed + (name.starts_with("prop_") ? (uint64_t)r.attempt - 1 : 0);
    if (!corpus.empty()) {
        r.corpus = Path(filesystem::path(corpus).filename());
        wo.input = corpus;
        if (mutation) {
            auto bytes = Read(corpus, 1024 * 1024);
            auto state = o.seed + (uint64_t)mutation;
            if (bytes.empty()) bytes += (char)Random(state);
            else bytes[Random(state) % bytes.size()] ^= (char)(1u << (Random(state) % 8));
            wo.input = dir + "/mutation";
            Write(wo.input, bytes);
            Append(r.corpus, ":mutation:", mutation);
        }
        r.input_path = wo.input;
    }
    wo.deadline_ns = WorkerClockNs() + chrono::duration_cast<chrono::nanoseconds>(o.timeout).count();
    if (name != "main" || !o.coverage.empty()) {
        args.push_back(r.id);
        args.push_back(to_string(r.seed));
        args.push_back(to_string(wo.deadline_ns));
        args.push_back(dir + '/');
        args.push_back(resource);
        args.push_back(o.coverage.empty() ? "" : "coverage");
    }
    for (int i = 0; i < 2; i++) if (!expected.streams[i].empty()) {
        if (o.update) {
            r.snapshot_path[i] = cat(dir, "/output-", i);
            r.snapshot_target[i] = expected.streams[i];
            r.output[i].snapshot.reset(fopen(r.snapshot_path[i].c_str(), "wb"));
            if (!r.output[i].snapshot) throw CompileError { "cannot stage output fixture" };
        } else {
            r.output[i].expected.reset(fopen(expected.streams[i].c_str(), "rb"));
            if (!r.output[i].expected) throw CompileError { "cannot open output fixture" };
        }
    }
    r.worker = CaptureWorker(args, wo, r, budget, o.sanitize);
    reservation.Release();
    for (auto &s : r.output) {
        s.expected.reset();
        if (s.snapshot && fclose(s.snapshot.release())) s.compare_error = true;
    }
    if (o.sanitize && FileExists(control + ".sanitizer")) { r.status = ResultStatus::sanitizer_error; return; }
    if (WorkerFailure(r, false, o.sanitize)) return;
    if (o.backend == "jit" && r.worker.status == 2 && FileExists(control + ".setup-error")) {
        r.status = ResultStatus::infra_error;
        r.detail = Read(control + ".setup-error", 4096);
        return;
    }
    if (o.backend == "jit" && FileExists(control + ".jit"))
        r.tinycc_us = Number(Read(control + ".jit", 32), INT64_MAX, "TinyCC duration");
    auto t = ReadTerminal(control);
    if (!t) {
        r.status = r.worker.status == 2 ? ResultStatus::backend_error : ResultStatus::missing_completion;
        if (r.worker.status == 2) r.phase = TestPhase::backend_setup;
        return;
    }
    r.phase = t->phase;
    r.terminal_kind = t->kind;
    auto status = (uint32_t)t->code;
    #ifndef _WIN32
        status &= 255;
    #endif
    if (r.worker.status != status) { r.status = ResultStatus::invalid_completion; return; }
    if (expected.abort_expected) {
        if (t->kind != TerminalKind::abort || r.worker.status != 1 || r.phase != expected.phase ||
            t->message.find(expected.abort) == string::npos) {
            r.status = ResultStatus::abort_mismatch;
            r.detail = cat("expected runtime abort in ", PhaseName(expected.phase));
            return;
        }
    } else if (t->kind != TerminalKind::complete || t->code != 0 || r.phase != TestPhase::finalization) {
        r.status = t->kind == TerminalKind::abort ? ResultStatus::abort :
                   t->kind == TerminalKind::exit ? ResultStatus::early_exit : ResultStatus::runtime_error;
        r.detail = std::move(t->message);
        return;
    }
    if (!expected.abort_expected && t->line == 1) {
        r.status = ResultStatus::failed; r.detail = std::move(t->message); return;
    }
    for (int i = 0; i < 2; i++) {
        if (r.output[i].compare_error) { r.status = ResultStatus::infra_error; r.detail = "cannot read output fixture"; return; }
        if (auto m = r.output[i].mismatch) {
            r.status = ResultStatus::output_mismatch;
            r.detail = cat(i ? "stderr" : "stdout", " differs at byte ", *m);
            return;
        }
    }
    r.status = !expected.abort_expected && t->line == 2 ? ResultStatus::skipped : ResultStatus::passed;
    if (!expected.abort_expected) r.detail = std::move(t->message);
    if (!o.coverage.empty() && t->kind == TerminalKind::complete) r.hits_path = control + ".coverage";
    if (name.starts_with("bench_") && r.status == ResultStatus::passed)
        r.body_ns = (int64_t)Number(Read(control + ".duration", 32), INT64_MAX, "benchmark duration");
}

inline bool Coverage(const Options &o, const vector<Root> &roots, const vector<size_t> &selected,
                     const vector<Result> &builds, const vector<Result> &attempts, string &s) {
    if (o.coverage.empty()) return true;
    using Key = tuple<string, int, string>;
    map<Key, bool> items;
    bool complete = !WorkerInterrupted();
    for (auto i : selected) {
        if (roots[i].compile_fail) continue;
        if (builds[i].status != ResultStatus::build_ready) { complete = false; continue; }
        auto manifest = ReadJson(roots[i].scratch + "/coverage.json", 16 * TEST_RETAIN_LIMIT);
        string merged(65536, '\0');
        bool measured = false;
        for (auto &r : attempts) if (r.hits_path.starts_with(roots[i].scratch + '/')) {
            string bytes;
            try { bytes = Read(r.hits_path, 65536); }
            catch (const CompileError &) { complete = false; continue; }
            if (bytes.size() != merged.size()) { complete = false; continue; }
            measured = true;
            for (size_t j = 0; j < bytes.size(); j++) merged[j] |= bytes[j];
        }
        if (!measured) complete = false;
        for (auto &m : manifest.arr) {
            auto id = (size_t)m.Get("id")->num;
            if (id >= merged.size()) throw CompileError { "invalid coverage manifest id" };
            items[{ m.Str("file"), (int)m.Get("line")->num, m.Str("function") }] |= merged[id] != 0;
        }
    }
    for (auto &r : attempts) if (!r.id.empty() && r.hits_path.empty()) complete = false;
    size_t hits = 0;
    string prev;
    if (o.coverage_format == "json") Append(s, "{\"version\":1,\"complete\":", complete, ",\"items\":[");
    for (auto &[key, hit] : items) {
        auto &[file, line, name] = key;
        hits += hit;
        if (o.coverage_format == "json") {
            Append(s, s.back() == '[' ? "" : ",", "{\"file\":", Quote(file), ",\"line\":", line,
                   ",\"function\":", Quote(name), ",\"hit\":", hit, '}');
        } else {
            if (file != prev) {
                if (!prev.empty()) s += "end_of_record\n";
                Append(s, "SF:", file, '\n'); prev = file;
            }
            if (name.empty()) Append(s, "DA:", line, ',', (int)hit, '\n');
            else Append(s, "FN:", line, ',', name, "\nFNDA:", (int)hit, ',', name, '\n');
        }
    }
    if (o.coverage_format == "json") s += "]}\n";
    else if (!prev.empty()) s += "end_of_record\n";
    return complete && !items.empty() && 100.0 * hits / items.size() >= o.coverage_min;
}

inline string Xml(string_view bytes) {
    string out;
    for (const char *p = bytes.data(), *end = p + bytes.size(); p < end;) {
        auto ch = Utf8CharAt(p, end);
        if (ch.empty()) { out += "\xef\xbf\xbd"; p++; continue; }
        p += ch.size();
        if (ch == "&") out += "&amp;";
        else if (ch == "<") out += "&lt;";
        else if (ch == ">") out += "&gt;";
        else if (ch == "\"") out += "&quot;";
        else if (ch == "\r") out += "&#13;";
        else if (ch == "\n") out += "&#10;";
        else if (ch == "\t") out += "&#9;";
        else if ((unsigned char)ch[0] < 32 || ch == "\xef\xbf\xbe" || ch == "\xef\xbf\xbf") out += "\xef\xbf\xbd";
        else out += ch;
    }
    return out;
}
inline bool Reportable(const Result &r) { return r.status != ResultStatus::not_run && r.status != ResultStatus::build_ready; }

struct ReportCounts {
    size_t n = 0, failed = 0, skipped = 0;
    explicit ReportCounts(const vector<Result *> &results) {
        for (auto r : results) if (Reportable(*r)) {
            n++; failed += !r->Pass(); skipped += r->status == ResultStatus::skipped;
        }
    }
    string JsonSummary() const {
        return cat("{\"version\":1,\"type\":\"summary\",\"results\":", n, ",\"failed\":", failed, ",\"skipped\":", skipped, '}');
    }
};

inline string JsonResult(const Result &r) {
    auto s = cat("{\"version\":1,\"type\":\"result\",\"id\":", Quote(r.id), ",\"status\":", Quote(StatusName(r.status)),
                 ",\"attempt\":", r.attempt, ",\"duration_ms\":", r.ms, ",\"detail\":", Quote(r.detail),
                 ",\"goose_ms\":", r.goose_ms, ",\"backend_build_ms\":", r.backend_ms,
                 ",\"tinycc_us\":", r.tinycc_us, ",\"native_link_us\":", r.native_link_us,
                 ",\"cache_hit\":", r.cache_hit,
                 ",\"seed\":", r.seed, ",\"corpus\":", Quote(r.corpus), ",\"body_ns\":", r.body_ns,
                 ",\"phase\":", Quote(PhaseName(r.phase)), ",\"terminal\":", Quote(TerminalKindName(r.terminal_kind)),
                 ",\"raw_status\":", r.worker.status);
    for (int i = 0; i < 2; i++) {
        auto k = i ? "stderr" : "stdout";
        auto &c = r.output[i];
        Append(s, ",\"", k, "\":", Quote(c.retained), ",\"", k, "_omitted\":", c.total - c.retained.size());
        if (c.mismatch) Append(s, ",\"", k, "_mismatch\":", *c.mismatch);
    }
    s += '}';
    return s;
}

inline void ReportStructured(const vector<Result *> &results, const Options &o) {
    ReportCounts counts(results);
    auto [n, failed, skipped] = counts;
    if (o.format == "junit") printf("<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<testsuite name=\"goose test\" tests=\"%zu\" failures=\"%zu\" skipped=\"%zu\">\n", n, failed, skipped);
    for (auto r : results) {
        if (!Reportable(*r)) continue;
        if (o.format == "jsonl") puts(JsonResult(*r).c_str());
        else if (o.format == "junit") {
            printf("  <testcase name=\"%s\" time=\"%.3f\">\n", Xml(r->id).c_str(), (double)r->ms / 1000);
            if (!r->Pass()) printf("    <failure type=\"%s\">%s</failure>\n", StatusName(r->status), Xml(r->detail).c_str());
            if (r->status == ResultStatus::skipped) printf("    <skipped message=\"%s\"/>\n", Xml(r->detail).c_str());
            for (int i = 0; i < 2; i++) {
                auto k = i ? "system-err" : "system-out";
                printf("    <%s>%s</%s>\n", k, Xml(r->output[i].retained).c_str(), k);
            }
            puts("  </testcase>");
        }
    }
    if (o.format == "junit") puts("</testsuite>");
    else puts(counts.JsonSummary().c_str());
}

// Preserve the previous file until a complete replacement can be published.
struct StagedOutput {
    filesystem::path target, parent, directory, file;
    explicit StagedOutput(const filesystem::path &path) : target(path) {
        filesystem::create_directories(target.parent_path());
        parent = filesystem::canonical(target.parent_path());
        auto tag = chrono::steady_clock::now().time_since_epoch().count();
        for (int i = 0; i < 100; i++) {
            auto candidate = parent / cat(".goose-test-output-", tag, '-', i);
            if (filesystem::create_directory(candidate)) {
                directory = std::move(candidate);
#ifndef _WIN32
                std::error_code ec;
                filesystem::permissions(directory, filesystem::perms::owner_all, ec);
                if (ec) {
                    filesystem::remove(directory);
                    throw CompileError { cat("cannot secure output staging: ", ec.message()) };
                }
#endif
                file = directory / "output";
                return;
            }
        }
        throw CompileError { cat("cannot stage output: ", Path(target)) };
    }
    StagedOutput(const StagedOutput &) = delete;
    StagedOutput &operator=(const StagedOutput &) = delete;
    ~StagedOutput() {
        std::error_code ec;
        filesystem::remove_all(directory, ec);
    }

    void Publish(bool replace, bool private_file = true) const {
        if (filesystem::canonical(target.parent_path()) != parent)
            throw CompileError { cat("output directory changed: ", Path(target)) };
        auto destination = parent / target.filename();
#ifndef _WIN32
        // Reports may contain captured output. Preserve the mode of an
        // existing fixture when replacing it in snapshot update mode.
        if (private_file) {
            filesystem::permissions(file, filesystem::perms::owner_read | filesystem::perms::owner_write);
        } else if (auto existing = filesystem::status(destination); filesystem::is_regular_file(existing)) {
            auto mode = existing.permissions() & (filesystem::perms::owner_all | filesystem::perms::group_all |
                                                  filesystem::perms::others_all);
            filesystem::permissions(file, mode);
        }
#else
        (void)private_file;
#endif
        auto ec = replace ? RenamePath(Path(file), Path(destination)) : PublishNewFile(file, destination);
        if (ec) throw CompileError { cat("cannot publish ", Path(target), ": ", ec.message()) };
    }
};

inline bool SameOutputPath(const filesystem::path &a, const filesystem::path &b) {
    if (filesystem::weakly_canonical(a) == filesystem::weakly_canonical(b)) return true;
    std::error_code ec;
    return filesystem::equivalent(a, b, ec);
}

inline void CheckOutput(const filesystem::path &path, const vector<string> &inputs,
                        const vector<filesystem::path> &outputs, bool replace) {
    auto st = filesystem::symlink_status(path);
    if (st.type() != filesystem::file_type::not_found &&
        (!replace || !filesystem::is_regular_file(st) || IsReparsePoint(path)))
        throw CompileError { cat("invalid output destination: ", Path(path)) };
    for (auto &input : inputs) if (!input.empty() && SameOutputPath(path, input))
        throw CompileError { cat("output ", Path(path), " conflicts with input ", input) };
    auto name = Path(filesystem::weakly_canonical(path));
    for (auto &output : outputs) if (&path != &output) {
        auto other = Path(filesystem::weakly_canonical(output));
        if (name.starts_with(other + '/') || other.starts_with(name + '/') || SameOutputPath(path, output))
            throw CompileError { cat("output destination conflicts with ", Path(output)) };
    }
}

inline void ReportJsonFile(const vector<Result *> &results, const filesystem::path &path) {
    ofstream out(path, ios::binary | ios::trunc);
    if (!out) throw CompileError { cat("cannot open JSON report file: ", Path(path)) };
    out << "{\n  \"version\": 1,\n  \"results\": [";
    bool first = true;
    for (auto r : results) if (Reportable(*r)) {
        out << (first ? "\n    " : ",\n    ") << JsonResult(*r);
        first = false;
    }
    if (!first) out << "\n  ";
    out << "],\n  \"summary\": " << ReportCounts(results).JsonSummary() << "\n}\n";
    out.close();
    if (!out) throw CompileError { cat("cannot write JSON report file: ", Path(path)) };
}

class TextReport {
    static constexpr size_t width = 72;
    const size_t collected;
    const bool verbose, color;
    size_t completed = 0, passed = 0, skipped = 0, column = 0;
    string_view file;
    vector<const Result *> failures, errors, benchmarks;

    void Paint(string_view text, const char *style) const {
        if (color) fputs(style, stdout);
        fwrite(text.data(), 1, text.size(), stdout);
        if (color) fputs("\033[0m", stdout);
    }

    void Rule(string_view title, char fill, const char *style = "\033[1m") const {
        size_t pads = title.size() + 2 < width ? width - title.size() - 2 : 2;
        Paint(cat(string(pads / 2, fill), ' ', title, ' ', string((pads + 1) / 2, fill)), style);
        putchar('\n');
    }

    void Percent(size_t used) const {
        auto percent = cat('[', (size_t)(100.0 * completed / collected), "%]");
        auto space = used + percent.size() < width ? width - used - percent.size() : 1;
        printf("%*s%s\n", (int)space, "", percent.c_str());
    }

    static string Name(const Result &r) {
        return r.attempt > 1 ? cat(r.id, " [attempt ", r.attempt, ']') : r.id;
    }

    void Detail(const Result &r, bool problem) const {
        if (!r.detail.empty()) puts(r.detail.c_str());
        else if (problem) puts(StatusName(r.status));
        if (verbose && r.body_ns) printf("  %lld ns\n", (long long)r.body_ns);
        for (int i = 0; i < 2; i++) {
            auto &c = r.output[i];
            if (!c.total) continue;
            Rule(i ? "Captured stderr" : "Captured stdout", '-');
            if (!c.retained.empty()) {
                fwrite(c.retained.data(), 1, c.retained.size(), stdout);
                if (c.retained.back() != '\n') putchar('\n');
            }
            if (c.total > c.retained.size())
                printf("[%llu bytes omitted]\n", (unsigned long long)(c.total - c.retained.size()));
        }
    }

public:
    TextReport(const Options &o, size_t n)
        : collected(n), verbose(o.verbose), color(o.color != "never" && StdoutColor(o.color == "always")) {
        Rule("goose test session", '=');
        printf("backend: %s | jobs: %d\ncollected %zu %s\n\n", o.backend.c_str(), o.jobs, n, n == 1 ? "case" : "cases");
        fflush(stdout);
    }

    void EndRow() {
        if (!column) return;
        Percent(column);
        column = 0;
        fflush(stdout);
    }

    // A regular build is a prerequisite, not an attempt. A compile-fail test,
    // on the other hand, gets its test outcome from the build worker itself.
    void Show(string_view root, const Result &r, bool is_attempt, bool last_in_row = false) {
        if (r.status == ResultStatus::not_run || r.status == ResultStatus::build_ready) return;
        auto warmup = r.status == ResultStatus::warmup;
        auto error = !r.Pass() && !warmup && (!is_attempt || r.status == ResultStatus::compile_error ||
            r.status == ResultStatus::build_error || r.status == ResultStatus::build_timeout || r.status == ResultStatus::native_build_disabled ||
            r.status == ResultStatus::backend_error || r.status == ResultStatus::backend_unsupported || r.status == ResultStatus::infra_error ||
            r.status == ResultStatus::interrupted || r.status == ResultStatus::missing_completion || r.status == ResultStatus::invalid_completion ||
            r.phase == TestPhase::backend_setup);
        auto skip = r.status == ResultStatus::skipped;
        auto ok = r.Pass() || warmup;
        const char *name = warmup ? "WARMUP" : skip ? "SKIPPED" : ok ? "PASSED" : error ? "ERROR" : "FAILED";
        const char *style = skip ? "\033[33m" : ok ? "\033[32m" : "\033[31m";
        if (column && (file != root || column >= width - 7)) EndRow();
        completed += is_attempt;
        if (!ok) (error ? errors : failures).push_back(&r);
        else if (skip) skipped++;
        else if (!warmup) passed++;
        if (r.body_ns && !warmup) benchmarks.push_back(&r);
        if (verbose) {
            auto id = Name(r);
            printf("%s ", id.c_str());
            Paint(name, style);
            Percent(id.size() + 1 + strlen(name));
            Detail(r, !ok);
        } else {
            if (!column) {
                file = root;
                printf("%.*s ", (int)root.size(), root.data());
                column = root.size() + 1;
            }
            auto mark = skip ? 's' : ok ? '.' : error ? 'E' : 'F';
            Paint(string_view(&mark, 1), style);
            column++;
            if (last_in_row) EndRow();
        }
        fflush(stdout);
    }

    void Finish(double seconds, bool interrupted, bool failfast) {
        EndRow();
        auto section = [&](const auto &items, const char *title) {
            if (verbose || items.empty()) return;
            putchar('\n');
            Rule(title, '=');
            for (auto r : items) {
                Rule(Name(*r), '_');
                Detail(*r, true);
            }
        };
        section(failures, "FAILURES");
        section(errors, "ERRORS");
        if (!verbose && !benchmarks.empty()) {
            putchar('\n');
            Rule("BENCHMARKS", '=');
            for (auto r : benchmarks) printf("%s: %lld ns\n", Name(*r).c_str(), (long long)r->body_ns);
        }
        if (!failures.empty() || !errors.empty()) {
            putchar('\n');
            Rule("short test summary", '=');
            for (auto r : failures) printf("FAILED %s\n", Name(*r).c_str());
            for (auto r : errors) printf("ERROR %s\n", Name(*r).c_str());
        }
        if (interrupted) puts("Interrupted");
        else if (failfast && completed < collected) puts("Stopped after first failure (--fail-fast)");
        string summary;
        auto count = [&](size_t n, const char *what) {
            if (n) Append(summary, summary.empty() ? "" : ", ", n, ' ', what);
        };
        count(failures.size(), "failed");
        count(errors.size(), errors.size() == 1 ? "error" : "errors");
        count(passed, "passed");
        count(skipped, "skipped");
        count(collected - completed, "not run");
        if (summary.empty()) summary = "no results";
        char elapsed[64];
        snprintf(elapsed, sizeof(elapsed), " in %.2fs", seconds);
        Rule(summary + elapsed, '=', !errors.empty() || !failures.empty() || interrupted ? "\033[31m" :
             passed ? "\033[32m" : "\033[33m");
    }
};

struct Scratch {
    string path;
    Scratch() {
        auto base = filesystem::temp_directory_path();
        auto stamp = chrono::steady_clock::now().time_since_epoch().count();
        for (int i = 0; i < 1000; i++) {
            auto p = base / cat("goose-test-", stamp, '-', i);
            std::error_code ec;
            if (filesystem::create_directory(p, ec)) { path = Path(filesystem::canonical(p)); return; }
            if (ec) break;
        }
        throw CompileError { "cannot create test scratch directory" };
    }
    ~Scratch() { std::error_code ec; filesystem::remove_all(path, ec); }
};

inline uint64_t Random(uint64_t &state) {
    auto x = (state += 0x9e3779b97f4a7c15ull);
    x = (x ^ (x >> 30)) * 0xbf58476d1ce4e5b9ull;
    x = (x ^ (x >> 27)) * 0x94d049bb133111ebull;
    return x ^ (x >> 31);
}

inline int Command(const string &exe, const vector<string> &args) {
    auto start = chrono::steady_clock::now();
    auto o = ParseOptions(args);
    auto cwd = filesystem::canonical(filesystem::current_path());
    auto roots = Discover(o.paths, cwd, o.update);
    struct Plan {
        size_t root, entry;
        string id;
        int repeat;
        string corpus;
        int mutation = 0;
        bool benchmark = false;
    };
    vector<Plan> plan;
    vector<size_t> selected;
    vector<string> corpus;
    if (!o.corpus.empty()) {
        if (filesystem::is_symlink(filesystem::symlink_status(o.corpus))) throw CompileError { "corpus must not be a link" };
        for (auto &f : filesystem::directory_iterator(o.corpus)) {
            if (!filesystem::is_regular_file(f.symlink_status()) || Path(f.path().filename()).starts_with('.')) continue;
            if (f.file_size() > 1024 * 1024 || corpus.size() == 1024) throw CompileError { "corpus size limit exceeded" };
            corpus.push_back(Path(f.path()));
        }
        sort(corpus.begin(), corpus.end());
        if (corpus.empty()) throw CompileError { "empty corpus" };
    }
    auto matches = [](const vector<string> &filters, const string &id) {
        return any_of(filters.begin(), filters.end(), [&](auto &f) { return id.find(f) != string::npos; });
    };
    for (size_t i = 0; i < roots.size(); i++) {
        auto &r = roots[i];
        for (size_t j = 0; j < r.entries.size(); j++) {
            auto id = cat(r.id, "::", r.entries[j].name);
            auto leaf = string_view(id).substr(id.rfind("::") + 2);
            auto bench = leaf.starts_with("bench_"), fuzz = leaf.starts_with("fuzz_");
            if (!o.list && bench && !o.bench) continue;
            if (!o.list && fuzz && corpus.empty()) continue;
            if ((!o.filters.empty() && !matches(o.filters, id)) || matches(o.excludes, id)) continue;
            if (selected.empty() || selected.back() != i) selected.push_back(i);
            if (o.list) {
                if (!r.syntax_error.empty()) throw CompileError { r.syntax_error };
                if (r.entries[j].name == "<compile>") throw CompileError { cat(r.path, ": no test entries") };
                if (o.format == "jsonl") printf("{\"version\":1,\"type\":\"case\",\"id\":%s}\n", Quote(id).c_str());
                else puts(id.c_str());
            }
            if (!o.list && bench) {
                for (int k = 1 - o.warmup; k <= o.samples; k++) plan.push_back({ i, j, id, k, {}, 0, true });
            } else if (!o.list && fuzz) {
                int k = 0;
                for (auto &input : corpus) plan.push_back({ i, j, id, ++k, input });
                for (int m = 1; m <= o.mutations; m++) plan.push_back({ i, j, id, ++k, corpus[(m - 1) % corpus.size()], m });
            } else for (int k = 1; k <= (o.list || r.compile_fail ? 1 : o.repeat); k++) plan.push_back({ i, j, id, k });
        }
    }
    if (plan.empty()) throw CompileError { "no matching test cases" };
    if (o.list) return 0;
    vector<string> inputs { exe, o.input };
    inputs.insert(inputs.end(), corpus.begin(), corpus.end());
    for (auto &include : o.includes)
        if (FileExists(include)) inputs.push_back(AbsolutePath(include));
    vector<string> fixtures;
    auto protect = [&](const Expectation &e) {
        if (!e.input.empty()) inputs.push_back(e.input);
        for (auto &stream : e.streams) if (!stream.empty()) fixtures.push_back(stream);
    };
    for (auto &root : roots) {
        inputs.push_back(root.path);
        auto stem = root.path.substr(0, root.path.size() - 6);
        inputs.push_back(stem + ".expect.json");
        inputs.push_back(stem + ".build");
        protect(root.expect);
        for (auto &[name, e] : root.expect.cases) protect(e);
    }
    vector<filesystem::path> outputs;
    auto output = [&](const filesystem::path &path) {
        auto index = outputs.size();
        if (!path.empty()) outputs.push_back(path);
        return index;
    };
    auto json_output = output(o.json_report);
    auto coverage_output = output(o.coverage);
    auto reduce_output = output(o.reduce);
    auto snapshot_start = outputs.size();
    if (o.update) for (auto &p : plan) for (auto &stream : roots[p.root].Expected(p.entry).streams)
        if (!stream.empty()) output(stream);
    auto validate = [&](size_t index) {
        CheckOutput(outputs[index], inputs, outputs, o.reduce.empty() || index != reduce_output);
        if (index < snapshot_start) {
            for (auto &fixture : fixtures) if (SameOutputPath(outputs[index], fixture))
                throw CompileError { cat("output conflicts with fixture ", fixture) };
        } else {
            auto parent = outputs[index].parent_path();
            if (filesystem::canonical(parent) != parent)
                throw CompileError { cat("snapshot destination directory changed: ", Path(parent)) };
        }
    };
    auto validate_all = [&] {
        for (size_t i = 0; i < outputs.size(); i++) validate(i);
    };
    auto publish = [&](size_t index, bool replace, auto &&write_file) {
        validate(index);
        StagedOutput output_file(outputs[index]);
        write_file(output_file.file);
        validate(index);
        output_file.Publish(replace);
    };
    validate_all();
    if (o.shuffle) {
        auto state = o.seed;
        vector<size_t> slots;
        for (size_t i = 0; i < plan.size(); i++) if (!plan[i].benchmark) slots.push_back(i);
        for (size_t i = slots.size(); i > 1; i--) swap(plan[slots[i - 1]], plan[slots[Random(state) % i]]);
    }
    Scratch scratch;
    InstallWorkerInterruptHandler();
    optional<TextReport> text;
    if (o.format == "text") text.emplace(o, plan.size());
    if (o.cache && o.backend == "jit" && o.coverage.empty() && !o.fetch && !o.native && !o.verbose) {
        o.compiler_digest = CacheFileDigest(exe);
        if (!o.compiler_digest.empty()) {
            auto dir = filesystem::path(AbsolutePath(GooseHome())) / "build" / "test-c-v1";
            std::error_code ec;
            filesystem::create_directories(dir, ec);
            if (!ec) o.cache_dir = Path(dir);
        }
    }
    atomic<size_t> budget { TEST_RETAIN_LIMIT };
    atomic<bool> stopped { false };
    vector<Result> builds(roots.size()), attempts(plan.size());
    auto work = [&](size_t n, auto &&run, auto &&show) {
        const bool live = text.has_value();
        atomic<size_t> next { 0 };
        const auto workers = min((size_t)o.jobs, n);
        auto remaining = workers;
        mutex published;
        condition_variable changed;
        vector<bool> ready(live ? n : 0);
        vector<jthread> threads;
        for (size_t i = 0; i < workers; i++) threads.emplace_back([&] {
            while (!WorkerInterrupted() && !stopped.load()) {
                auto index = next.fetch_add(1);
                if (index >= n) break;
                run(index);
                if (live) {
                    { lock_guard lock(published); ready[index] = true; }
                    changed.notify_one();
                }
            }
            if (live) {
                { lock_guard lock(published); remaining--; }
                changed.notify_one();
            }
        });
        // Only the coordinator renders, and only after a worker has published
        // an outcome. Workers never wait for earlier results or for stdout.
        if (live) for (size_t i = 0; i < n; i++) {
            unique_lock lock(published);
            changed.wait(lock, [&] { return ready[i] || !remaining; });
            lock.unlock();
            show(i);
        }
    };
    auto guard = [&](Result &r, auto &&run) {
        try { run(); }
        catch (const CompileError &e) { r.status = ResultStatus::infra_error; r.detail = e.msg; }
        catch (const std::exception &e) { r.status = ResultStatus::infra_error; r.detail = e.what(); }
        r.detail.resize(min(r.detail.size(), size_t(4096)));
        if (o.failfast && !r.Pass() && r.status != ResultStatus::build_ready) stopped.store(true);
    };
    auto build_cwd = Path(cwd);
    size_t shown = 0;
    vector<bool> build_available(text ? roots.size() : 0), build_shown(text ? roots.size() : 0);
    auto show_outcome = [&](size_t i) {
        auto root = plan[i].root;
        auto last_in_row = i + 1 == plan.size() || plan[i + 1].root != root;
        if (builds[root].status == ResultStatus::build_ready) text->Show(roots[root].id, attempts[i], true, last_in_row);
        else if (!build_shown[root]) {
            build_shown[root] = true;
            text->Show(roots[root].id, builds[root], roots[root].compile_fail, true);
        }
    };
    work(selected.size(), [&](size_t k) {
        auto i = selected[k]; auto &root = roots[i]; auto &r = builds[i];
        root.scratch = cat(scratch.path, '/', i);
        r.id = root.id + (root.compile_fail ? "::compile_fail" : "::<build>");
        guard(r, [&] { Build(exe, root, o, build_cwd, r, budget); });
    }, [&](size_t k) {
        build_available[selected[k]] = true;
        // Some attempts (compile-fail cases) get their outcome during build.
        // Emit only the prefix that doesn't need a runtime attempt yet.
        while (shown < plan.size() && build_available[plan[shown].root] &&
               builds[plan[shown].root].status != ResultStatus::build_ready) show_outcome(shown++);
    });
    if (!outputs.empty()) {
        for (auto &root : roots) {
            if (!root.scratch.empty() && !root.build_inputs_complete) {
                if (WorkerInterrupted()) return 130;
                throw CompileError { cat("cannot publish test outputs: build dependencies unavailable for ", root.id) };
            }
            inputs.insert(inputs.end(), root.build_inputs.begin(), root.build_inputs.end());
        }
        validate_all();
    }
    auto attempt = [&](size_t i) {
        auto &p = plan[i]; auto &r = attempts[i];
        if (builds[p.root].status != ResultStatus::build_ready) return;
        r.id = p.id; r.attempt = p.repeat;
        r.goose_ms = builds[p.root].goose_ms;
        r.backend_ms = builds[p.root].backend_ms;
        r.native_link_us = builds[p.root].native_link_us;
        r.cache_hit = builds[p.root].cache_hit;
        guard(r, [&] { Attempt(exe, roots[p.root], p.entry, o, build_cwd, r, budget, i, p.corpus, p.mutation); });
        if (p.benchmark && p.repeat <= 0 && r.Pass()) r.status = ResultStatus::warmup;
    };
    auto show_attempt = [&](size_t i) {
        if (i < shown) return;
        show_outcome(i);
        shown = i + 1;
    };
    if (o.bench) {
        for (size_t i = 0; i < plan.size() && !WorkerInterrupted() && !stopped.load(); i++) {
            attempt(i);
            if (text) show_attempt(i);
        }
        if (text) while (shown < plan.size()) show_outcome(shown++);
    } else work(plan.size(), attempt, show_attempt);
    if (text) text->EndRow();
    if (!o.reduce.empty() && !WorkerInterrupted()) {
        auto until = chrono::steady_clock::now() + chrono::seconds(10);
        size_t tries = 0;
        for (size_t i = 0; i < attempts.size() && tries < 24; i++) {
            auto &r = attempts[i];
            if (r.input_path.empty() || (r.status != ResultStatus::failed && r.status != ResultStatus::abort &&
                                         r.status != ResultStatus::crash && r.status != ResultStatus::output_mismatch)) continue;
            auto &p = plan[i];
            auto matches = [&](const string &input) {
                auto opts = o;
                opts.timeout = min(o.timeout, chrono::duration_cast<chrono::milliseconds>(until - chrono::steady_clock::now()));
                if (opts.timeout.count() <= 0 || WorkerInterrupted()) return false;
                Result probe;
                probe.id = r.id;
                probe.attempt = r.attempt;
                Attempt(exe, roots[p.root], p.entry, opts, build_cwd, probe, budget, plan.size() + tries++, input);
                return probe.status == r.status && probe.phase == r.phase && probe.terminal_kind == r.terminal_kind &&
                       probe.worker.status == r.worker.status && probe.detail == r.detail &&
                       probe.output[0].mismatch == r.output[0].mismatch && probe.output[1].mismatch == r.output[1].mismatch;
            };
            if (WorkerInterrupted() || chrono::steady_clock::now() >= until) break;
            if (!matches(r.input_path)) continue;
            auto reduced = Read(r.input_path, 1024 * 1024);
            auto candidate = scratch.path + "/reduce-input";
            size_t chunk = (reduced.size() + 1) / 2, offset = 0;
            while (chunk && tries < 24 && chrono::steady_clock::now() < until && !WorkerInterrupted()) {
                if (offset >= reduced.size()) { chunk /= 2; offset = 0; continue; }
                auto bytes = reduced;
                bytes.erase(offset, chunk);
                Write(candidate, bytes);
                if (matches(candidate)) reduced = std::move(bytes);
                else offset += chunk;
            }
            if (!WorkerInterrupted()) {
                publish(reduce_output, false, [&](const filesystem::path &path) {
                    ofstream out(path, ios::binary);
                    out.write(reduced.data(), reduced.size());
                    out.close();
                    if (!out) throw CompileError { "cannot write reduced input" };
                });
            }
            break;
        }
    }
    vector<Result *> results;
    vector<bool> reported_build(roots.size());
    for (size_t i = 0; i < plan.size(); i++) {
        auto root = plan[i].root;
        if (builds[root].status != ResultStatus::build_ready) {
            if (!reported_build[root]) results.push_back(&builds[root]);
            reported_build[root] = true;
        } else if (attempts[i].status != ResultStatus::warmup) results.push_back(&attempts[i]);
    }
    Result coverage;
    if (!o.coverage.empty()) for (size_t i = 0; i < plan.size(); i++)
        if (!roots[plan[i].root].compile_fail && attempts[i].id.empty()) attempts[i].id = plan[i].id;
    string coverage_report;
    if (!Coverage(o, roots, selected, builds, attempts, coverage_report)) {
        coverage.id = "<coverage>"; coverage.status = ResultStatus::coverage_failure;
        coverage.detail = "coverage is incomplete or below the threshold";
        results.push_back(&coverage);
    }
    if (!o.coverage.empty()) publish(coverage_output, true, [&](const filesystem::path &path) {
        ofstream out(path, ios::binary);
        out.write(coverage_report.data(), coverage_report.size());
        out.close();
        if (!out) throw CompileError { cat("cannot write coverage report: ", o.coverage) };
    });
    if (!o.json_report.empty()) publish(json_output, true, [&](const filesystem::path &path) {
        ReportJsonFile(results, path);
    });
    if (o.update && !WorkerInterrupted() && all_of(results.begin(), results.end(), [](auto r) {
            return r->status == ResultStatus::build_ready || r->status == ResultStatus::passed || r->status == ResultStatus::skipped;
        })) {
        vector<pair<size_t, unique_ptr<StagedOutput>>> staged;
        for (auto &r : attempts) if (r.status == ResultStatus::passed) for (int i = 0; i < 2; i++) {
            auto &target = r.snapshot_target[i];
            if (target.empty()) continue;
            auto slot = find(outputs.begin() + snapshot_start, outputs.end(), filesystem::path(target)) - outputs.begin();
            validate(slot);
            auto file = make_unique<StagedOutput>(outputs[slot]);
            filesystem::copy_file(r.snapshot_path[i], file->file);
            staged.emplace_back(slot, std::move(file));
        }
        vector<string> published;
        for (auto &[slot, file] : staged) {
            if (WorkerInterrupted()) break;
            try {
                validate(slot);
                file->Publish(true, false);
            } catch (...) {
                if (!published.empty()) {
                    fputs("Snapshots already updated:\n", stderr);
                    for (auto &path : published) fprintf(stderr, "  %s\n", path.c_str());
                }
                throw;
            }
            published.push_back(Path(outputs[slot]));
        }
    }
    if (text) {
        text->Show(coverage.id, coverage, false);
        text->Finish(chrono::duration<double>(chrono::steady_clock::now() - start).count(), WorkerInterrupted(), stopped.load());
    } else ReportStructured(results, o);
    if (WorkerInterrupted()) return 130;
    int status = 0;
    for (auto r : results) if (r->status != ResultStatus::not_run && r->status != ResultStatus::build_ready && !r->Pass())
        status = max(status, r->status == ResultStatus::infra_error ? 2 : 1);
    return status;
}

} // namespace hosttest

inline int TestBuildWorker(const string &exe, const string &request) {
    try { return hosttest::BuildWorker(exe, request); }
    catch (const CompileError &e) { PrintDiagnosticText(e.msg); return 2; }
    catch (const std::exception &e) { PrintDiagnosticText(e.what()); return 2; }
}
inline int TestJitWorker(const string &exe, const string &artifact, const vector<string> &args) {
    try { return hosttest::JitWorker(exe, artifact, args); }
    catch (const CompileError &e) { PrintDiagnosticText(e.msg); return 2; }
    catch (const std::exception &e) { PrintDiagnosticText(e.what()); return 2; }
}
inline int TestCommand(const string &exe, const vector<string> &args) {
    try { return hosttest::Command(exe, args); }
    catch (const CompileError &e) { fprintf(stderr, "goose test: %s\n", e.msg.c_str()); return 2; }
    catch (const std::exception &e) { fprintf(stderr, "goose test: %s\n", e.what()); return 2; }
}

} // namespace goose
