// Goose compiler — the tools a build calls (docs/command_line.md §3): a
// C compiler with its C++ driver, cmake and git, found on this machine. A
// toolchain has a style, msvc or cc, which decides how flags and response
// files are spelled, and an id, which names what is built with it in the
// cache. GOOSE_HOME is where that cache and the compiler's settings live.
#pragma once

#include <filesystem>
#include <thread>

namespace goose {

// The environment variable, else ~/.goose. With forward slashes throughout,
// which every tool on Windows takes, so that paths made from it are all of
// one kind.
inline string GooseHome() {
    string home;
    if (auto env = getenv("GOOSE_HOME"); env && *env) home = env;
    else {
        #ifdef _WIN32
            auto profile = getenv("USERPROFILE");
        #else
            auto profile = getenv("HOME");
        #endif
        home = cat(profile && *profile ? profile : ".", "/.goose");
    }
    for (auto &c : home) if (c == '\\') c = '/';
    while (home.size() > 1 && home.back() == '/') home.pop_back();
    return home;
}

struct Toolchain {
    string name;      // msvc, clang-cl, clang, gcc, ftlc or cc.
    string style;     // msvc or cc: how flags and response files are spelled.
    string cc;        // The C driver's path.
    string cxx;       // The C++ driver's path, "" where there is none.
    string version;
    string desc;      // For people: "MSVC 19.44.35207 (toolset 14.44.35207)".
    vector<string> cflags;  // What every compile adds, to avoid a known miscompile of this version.
    string id;        // For the cache: name-version-hash of the path, style and cflags.
    string how;       // Where it was found: on PATH, in Visual Studio, --cc, ...
};

struct ToolInfo {
    string path;      // "" when not found.
    string version;
};

struct Tools {
    bool havecc = false;
    Toolchain cc;
    string ccwhy;     // Without a C compiler: what was looked for and what to do.
    ToolInfo cmake, git, spirv_opt;
    string home;
};

// --- helpers -----------------------------------------------------------------

inline string FirstLine(const string &text) {
    size_t i = 0;
    while (i < text.size()) {
        auto end = text.find('\n', i);
        if (end == string::npos) end = text.size();
        auto line = text.substr(i, end - i);
        while (!line.empty() && (line.back() == '\r' || line.back() == ' ')) line.pop_back();
        if (!line.empty()) return line;
        i = end + 1;
    }
    return "";
}

// The version a tool's banner names: what follows "version " (in any case),
// else the second word of ftlc's, else the line's last word.
inline string VersionIn(const string &line) {
    string lower = line;
    for (auto &c : lower) c = (char)tolower((unsigned char)c);
    auto at = lower.find("version ");
    if (at != string::npos) {
        auto start = at + 8;
        auto end = line.find_first_of(" \t,", start);
        return line.substr(start, end == string::npos ? string::npos : end - start);
    }
    if (lower.starts_with("ftlc ")) return line.substr(5, line.find(' ', 5) - 5);
    auto sp = line.find_last_of(' ');
    return sp == string::npos ? line : line.substr(sp + 1);
}

// cl's version is a dotted number (at least three components), even when
// the surrounding banner and architecture are localized. Do not put those
// words in the toolchain's cache name or use them to select its workarounds.
inline string MsvcVersionIn(const string &line) {
    auto start = line.find_first_of("0123456789");
    while (start != string::npos) {
        auto end = start;
        int dots = 0;
        for (;;) {
            end = line.find_first_not_of("0123456789", end);
            if (end == string::npos || line[end] != '.' || end + 1 == line.size() ||
                line[end + 1] < '0' || line[end + 1] > '9') break;
            ++dots;
            ++end;
        }
        if (dots >= 2) return line.substr(start, end - start);
        if (end == string::npos) break;
        start = line.find_first_of("0123456789", end);
    }
    return "";
}

inline string Hex8(const string &s) {
    uint64_t h = 14695981039346656037ull;
    for (auto c : s) h = (h ^ (uint8_t)c) * 1099511628211ull;
    char buf[9];
    snprintf(buf, sizeof buf, "%08x", (unsigned)(h >> 32));
    return buf;
}

inline string BaseName(const string &path) {
    auto pos = path.find_last_of("/\\");
    return pos == string::npos ? path : path.substr(pos + 1);
}

inline string LowerNoExe(string name) {
    for (auto &c : name) c = (char)tolower((unsigned char)c);
    if (name.size() > 4 && name.compare(name.size() - 4, 4, ".exe") == 0)
        name.resize(name.size() - 4);
    return name;
}

inline bool PathExists(const string &path) {
    std::error_code ec;
    return filesystem::exists(filesystem::path(path), ec);
}

// Renames `from` to `to`. On Windows a scanner (Defender, the indexer) may
// briefly hold a file just written, and while it does, renaming that file or
// a directory holding it is denied: those errors are retried, with doubling
// waits of about two seconds in all.
inline std::error_code RenamePath(const string &from, const string &to) {
    std::error_code ec;
    for (int wait = 1;; wait *= 2) {
        filesystem::rename(filesystem::path(from), filesystem::path(to), ec);
        #ifdef _WIN32
            // ERROR_ACCESS_DENIED and ERROR_SHARING_VIOLATION.
            auto held = ec.category() == std::system_category() &&
                        (ec.value() == 5 || ec.value() == 32);
            if (held && wait <= 1024) {
                std::this_thread::sleep_for(std::chrono::milliseconds(wait));
                continue;
            }
        #endif
        return ec;
    }
}

// A buffered write may fail only when the file is closed.
inline bool WriteFileChecked(const string &path, const string &text) {
    auto f = fopen(path.c_str(), "wb");
    if (!f) return false;
    auto ok = fwrite(text.data(), 1, text.size(), f) == text.size();
    return fclose(f) == 0 && ok;
}

// A file whose directory may not exist yet. False when it cannot be written.
inline bool WriteFileMakingDirs(const string &path, const string &text) {
    std::error_code ec;
    filesystem::create_directories(filesystem::path(path).parent_path(), ec);
    return WriteFileChecked(path, text);
}

// Writes `text` to `path` unless the file holds it already, so that its
// modification time, which a build tool goes by, moves only with its
// contents; and then whole, through `path`.tmp renamed over it, so that a
// reader in another process finds the old text or the new one, never a
// part. The caller keeps other writers of `path` out (a FileLock). False
// when it cannot be written.
inline bool WriteFileIfChanged(const string &path, const string &text) {
    string old;
    if (LoadFile(path, old) && old == text) return true;
    auto tmp = cat(path, ".tmp");
    return WriteFileMakingDirs(tmp, text) && !RenamePath(tmp, path);
}

// A response file's contents for a compiler of `style`. cl reads one in the
// ANSI code page unless a byte-order mark says it is UTF-8, which the paths
// in it are (goose.manifest).
inline string ResponseFileText(const string &text, const string &style) {
    return style == "msvc" ? cat("\xEF\xBB\xBF", text) : text;
}

// The program `name`'s version line, from the arguments that make it print
// one (`--version` for the gcc-style drivers and cmake and git; cl prints
// its banner when given nothing).
inline string ToolVersion(const string &path, const vector<string> &args, bool msvc = false) {
    vector<string> argv = { path };
    for (auto &a : args) argv.push_back(a);
    auto r = RunProcess(argv);
    if (!r.started) return "";
    auto line = FirstLine(r.output);
    return msvc ? MsvcVersionIn(line) : VersionIn(line);
}

inline ToolInfo FindTool(const string &name, const vector<string> &extradirs = {}) {
    ToolInfo t;
    t.path = FindOnPath(name);
    for (auto &dir : extradirs) {
        if (!t.path.empty()) break;
        auto cand = cat(dir, "/", name);
        #ifdef _WIN32
            cand += ".exe";
        #endif
        if (IsProgramFile(cand)) t.path = cand;
    }
    if (!t.path.empty()) t.version = ToolVersion(t.path, { "--version" });
    return t;
}

// PATH as this process was started with it, before ImportVcvars put Visual
// Studio's directories in front: where FindToolchain looks for a compiler
// "on PATH", so that it finds the same one whether or not something in this
// process imported vcvars first (building a CMake package does).
inline const char *InheritedPath() {
    static const string path = [] {
        auto p = getenv("PATH");
        return string(p ? p : "");
    }();
    return path.c_str();
}

// --- Visual Studio -------------------------------------------------------------

#ifdef _WIN32

// The newest Visual Studio's installation directory, by vswhere; "" for none.
inline string VsInstallDir() {
    static string found;
    static bool probed = false;
    if (probed) return found;
    probed = true;
    auto pf = getenv("ProgramFiles(x86)");
    auto vswhere = cat(pf ? pf : "C:\\Program Files (x86)",
                       "\\Microsoft Visual Studio\\Installer\\vswhere.exe");
    if (!IsProgramFile(vswhere)) return found;
    auto r = RunProcess({ vswhere, "-latest", "-prerelease", "-products", "*",
                          "-property", "installationPath" });
    if (r.started && r.code == 0) found = FirstLine(r.output);
    return found;
}

// Keep only the search directories added by vcvars. The rest belong to
// the invoking shell and can be different on the next build.
inline string VcvarsAdditions(const string &paths, const string &inherited) {
    auto each = [](const string &s, auto f) {
        for (size_t i = 0; i < s.size();) {
            auto e = s.find(';', i);
            if (e == string::npos) e = s.size();
            if (e > i) f(s.substr(i, e - i));
            i = e + 1;
        }
    };
    set<string> seen;
    each(inherited, [&](const string &p) { seen.insert(p); });
    string added;
    each(paths, [&](const string &p) {
        if (seen.insert(p).second) Append(added, added.empty() ? "" : ";", p);
    });
    return added;
}

// Running vcvars64.bat costs a second or two. Cache only the toolchain
// settings, since the inherited environment can include credentials.
inline bool ImportVcvars(bool refresh) {
    static bool imported = false;
    if (imported && !refresh) return true;
    auto vs = VsInstallDir();
    if (vs.empty()) return false;
    auto vcvars = cat(vs, "\\VC\\Auxiliary\\Build\\vcvars64.bat");
    if (!IsProgramFile(vcvars)) return false;
    std::error_code ec;
    auto mtime = filesystem::last_write_time(filesystem::path(vcvars), ec).time_since_epoch().count();
    auto header = cat("# vcvars additions ", vcvars, " ", (long long)mtime, "\n");
    auto cachedir = cat(GooseHome(), "/toolchain");
    auto cachefile = cat(cachedir, "/vcvars64-", Hex8(vcvars), ".env");
    const set<string> paths = { "PATH", "INCLUDE", "LIB", "LIBPATH" };
    const set<string> settings = { "VCINSTALLDIR", "VCTOOLSVERSION", "VCTOOLSINSTALLDIR",
        "VSINSTALLDIR", "VISUALSTUDIOVERSION", "WINDOWSSDKDIR", "WINDOWSSDKVERSION",
        "UNIVERSALCRTSDKDIR", "UCRTVERSION", "WINDOWSSDKBINPATH", "WINDOWSSDKVERBINPATH",
        "VSCMD_ARG_HOST_ARCH", "VSCMD_ARG_TGT_ARCH" };
    string env;
    auto cached = !refresh && LoadFile(cachefile, env) && env.starts_with(header);
    if (cached) {
        env.erase(0, header.size());
    } else {
        // Through a batch file of our own: cmd's own quoting would otherwise
        // have to agree with the runner's.
        auto bat = cat(cachedir, "/vcvars64-probe.bat");
        auto probe = cat("@echo off\r\ncall \"", vcvars, "\" >nul 2>&1\r\nif errorlevel 1 exit /b 1\r\n");
        for (auto &key : paths) Append(probe, "set ", key, " 2>nul\r\n");
        for (auto &key : settings) Append(probe, "set ", key, " 2>nul\r\n");
        if (!WriteFileMakingDirs(bat, probe + "exit /b 0\r\n")) return false;
        auto r = RunProcess({ "cmd.exe", "/d", "/c", bat }, "", false, false);
        if (!r.started || r.code != 0) return false;
        env = r.output;
    }
    InheritedPath();   // Taken before the PATH below replaces it.
    map<string, string> selected;
    for (size_t i = 0; i < env.size();) {
        auto end = env.find('\n', i);
        if (end == string::npos) end = env.size();
        auto line = env.substr(i, end - i);
        i = end + 1;
        while (!line.empty() && line.back() == '\r') line.pop_back();
        auto eq = line.find('=');
        if (eq == string::npos || eq == 0) continue;
        // cmd's set matches prefixes, including unrelated variables.
        auto key = line.substr(0, eq);
        for (auto &c : key) c = (char)toupper((unsigned char)c);
        if (paths.count(key) || settings.count(key)) selected[key] = line.substr(eq + 1);
    }
    string data = header;
    for (auto &[key, value] : selected) {
        string inherited;
        if (paths.count(key))
            if (auto prior = getenv(key.c_str())) inherited = prior;
        if (!cached && !inherited.empty()) value = VcvarsAdditions(value, inherited);
        if (value.empty()) continue;
        Append(data, key, "=", value, "\n");
        SetEnvVar(key, inherited.empty() ? value : cat(value, ";", inherited));
    }
    if (!cached) WriteFileMakingDirs(cachefile, data);
    imported = true;
    return true;
}

inline string VsLlvmTool(const string &name) {
    auto vs = VsInstallDir();
    if (vs.empty()) return "";
    auto path = cat(vs, "\\VC\\Tools\\Llvm\\x64\\bin\\", name, ".exe");
    return IsProgramFile(path) ? path : "";
}

inline vector<string> VsCmakeDirs() {
    auto vs = VsInstallDir();
    if (vs.empty()) return {};
    return { cat(vs, "\\Common7\\IDE\\CommonExtensions\\Microsoft\\CMake\\CMake\\bin") };
}

#endif

// cmake and ninja, on PATH or where Visual Studio installs its own.
inline string CMakePath() {
    #ifdef _WIN32
        return FindTool("cmake", VsCmakeDirs()).path;
    #else
        return FindOnPath("cmake");
    #endif
}

inline string NinjaPath() {
    auto p = FindOnPath("ninja");
    #ifdef _WIN32
        if (p.empty()) {
            auto vs = VsInstallDir();
            if (!vs.empty()) {
                auto cand = cat(vs, "\\Common7\\IDE\\CommonExtensions\\Microsoft\\CMake\\Ninja\\ninja.exe");
                if (IsProgramFile(cand)) p = cand;
            }
        }
    #endif
    return p;
}

// --- instruction-set levels ----------------------------------------------------

// The level of the machine the compiler runs on, as a program's runtime
// finds its own (runtime.h, gs_simd_detect): 0 the target's baseline, 1 AVX2
// with FMA, BMI1, BMI2, LZCNT and POPCNT, 2 AVX-512 F, BW, CD, DQ and VL as
// well, each with the operating system saving its registers.
inline int HostSimdLevel() {
    #if defined(_M_X64) || defined(__x86_64__)
        auto cpuid = [](unsigned leaf, unsigned r[4]) {
            #if defined(_MSC_VER) && !defined(__clang__)
                int v[4];
                __cpuidex(v, (int)leaf, 0);
                for (int i = 0; i < 4; i++) r[i] = (unsigned)v[i];
            #else
                __asm__ volatile("cpuid" : "=a"(r[0]), "=b"(r[1]), "=c"(r[2]), "=d"(r[3])
                                         : "a"(leaf), "c"(0));
            #endif
        };
        unsigned r[4];
        cpuid(0, r);
        if (r[0] < 7) return 0;
        cpuid(1, r);
        auto need1 = 1u << 27 | 1u << 28 | 1u << 23 | 1u << 12;   // OSXSAVE, AVX, POPCNT, FMA.
        if ((r[2] & need1) != need1) return 0;
        #if defined(_MSC_VER) && !defined(__clang__)
            auto xcr0 = (unsigned)_xgetbv(0);
        #else
            unsigned xcr0, xhi;
            __asm__ volatile("xgetbv" : "=a"(xcr0), "=d"(xhi) : "c"(0));
            (void)xhi;
        #endif
        if ((xcr0 & 0x6) != 0x6) return 0;                        // XMM and YMM state.
        cpuid(7, r);
        auto b7 = r[1];
        auto need7 = 1u << 5 | 1u << 3 | 1u << 8;                 // AVX2, BMI1, BMI2.
        if ((b7 & need7) != need7) return 0;
        cpuid(0x80000000u, r);
        if (r[0] < 0x80000001u) return 0;
        cpuid(0x80000001u, r);
        if (!(r[2] & (1u << 5))) return 0;                        // LZCNT.
        if ((xcr0 & 0xe0) != 0xe0) return 1;                      // Opmask and ZMM state.
        auto need512 = 1u << 16 | 1u << 17 | 1u << 28 | 1u << 30 | 1u << 31;   // F, DQ, CD, BW, VL.
        return (b7 & need512) == need512 ? 2 : 1;
    #else
        return 0;
    #endif
}

// --simd's argument: a level by its x86-64 name (sse2, avx2, avx512) or
// `native`, this machine's, which a program is then built for and for
// nothing else, or with a + after it for that level and the ones above it,
// chosen at run time. `min` is the level the whole program is built for and
// `max` the highest it has versions for (runtime.h's GS_SIMD).
inline bool ParseSimdLevels(string_view s, int &min, int &max) {
    auto up = !s.empty() && s.back() == '+';
    if (up) s.remove_suffix(1);
    auto lv = s == "sse2" ? 0 : s == "avx2" ? 1 : s == "avx512" ? 2
              : s == "native" ? HostSimdLevel() : -1;
    if (lv < 0) return false;
    min = lv;
    max = up ? 2 : lv;
    return true;
}

// --- the C toolchain -----------------------------------------------------------

// Fills in what the driver at `cc` says about itself: its version, the
// description, the id.
inline Toolchain DescribeToolchain(const string &name, const string &style, const string &cc,
                                   const string &cxx, const string &how) {
    Toolchain t;
    t.name = name;
    t.style = style;
    t.cc = cc;
    t.cxx = cxx;
    t.how = how;
    if (name == "msvc") {
        t.version = ToolVersion(cc, {}, true);
        auto toolset = getenv("VCToolsVersion");
        t.desc = cat("MSVC ", t.version, toolset ? cat(" (toolset ", toolset, ")") : string());
        // Switches that only cl 19.51 gets, for two of its miscompiles
        // (test/cc_bugs/README.md); older versions refuse a /d2 name they do
        // not know. scripts/toolchain.py passes the same ones to the suite's
        // cl.
        //
        // C compiler bug workaround [msvc-fill-copy]: 19.51 (toolset 14.51)
        // compiles a copy out of memory that a loop just filled with one
        // value, 4 KB or more of it, as a memset of that value's low byte, at
        // /O1 as at /O2: an i64 fill of 1 copies as 0x0101010101010101.
        // /d2ssa-patterns-intrinsic- turns off the SSA intrinsic rewrites,
        // new in 19.51, that do it; 19.44 and 19.52 copy correctly.
        //
        // C compiler bug workaround [msvc-shift-sign]: 19.51 takes the sign of
        // a narrow value shifted left in 64 bits and narrowed again, as in
        // (int8_t)((uint64_t)k << 5) < 0, from k before the shift.
        // /d2ssa-patterns-cmp- turns off the SSA compare patterns, also new
        // in 19.51, that do it; 19.44 and 19.52 are right. With those
        // patterns off, 19.51 at /arch:AVX2 spent over 30 minutes compiling
        // one function of nested loops with many exits that takes it a second
        // otherwise, and a second again with the induction variable analysis
        // of loops with several exits (new since 19.38) off as well, so
        // /d2ssa-loop-iv-multi-exit- always goes with /d2ssa-patterns-cmp-.
        if (t.version.rfind("19.51.", 0) == 0) {
            t.cflags.push_back("/d2ssa-patterns-intrinsic-");
            t.cflags.push_back("/d2ssa-patterns-cmp-");
            t.cflags.push_back("/d2ssa-loop-iv-multi-exit-");
        }
    } else {
        t.version = ToolVersion(cc, { "--version" });
        t.desc = cat(name, " ", t.version);
        #if defined(_M_X64) || defined(__x86_64__)
            // ftlc compiles for Haswell unless told otherwise, where a
            // program is built for the target's baseline (--simd raises it).
            if (name == "ftlc") t.cflags.push_back("-march=x86-64");
        #endif
    }
    auto key = cat(cc, "|", style);
    for (auto &f : t.cflags) Append(key, "|", f);
    t.id = cat(name, "-", t.version, "-", Hex8(key));
    return t;
}

// What the gcc-style driver at `path` is, by its banner: clang, gcc, ftlc,
// or just cc.
inline string DriverKind(const string &path) {
    auto r = RunProcess({ path, "--version" });
    if (!r.started) return "cc";
    string lower = r.output;
    for (auto &c : lower) c = (char)tolower((unsigned char)c);
    if (lower.starts_with("ftlc ")) return "ftlc";
    if (lower.find("clang") != string::npos) return "clang";
    if (lower.find("gcc") != string::npos || lower.find("free software foundation") != string::npos)
        return "gcc";
    return "cc";
}

// The C++ driver beside a gcc-style C driver: the same name with ++ (clang++,
// g++), next to it or on PATH; c++ on PATH for a plain cc. ftlc is both.
inline string CxxBeside(const string &kind, const string &cc) {
    if (kind == "ftlc") return cc;
    auto plus = kind == "clang" ? "clang++" : kind == "gcc" ? "g++" : "c++";
    auto dir = cc.substr(0, cc.find_last_of("/\\") + 1);
    for (auto ext : { "", ".exe" }) {
        auto cand = cat(dir, plus, ext);
        if (!dir.empty() && IsProgramFile(cand)) return cand;
    }
    return FindOnPath(plus, InheritedPath());
}

inline Toolchain GccStyle(const string &cc, const string &how, const string &kind = "") {
    auto k = kind.empty() ? DriverKind(cc) : kind;
    return DescribeToolchain(k, "cc", cc, CxxBeside(k, cc), how);
}

inline Toolchain MsvcStyle(const string &name, const string &cc, const string &how) {
    return DescribeToolchain(name, "msvc", cc, cc, how);
}

// ftlc, on PATH or where its installer puts it; "" for none.
inline string FtlcPath() {
    auto p = FindOnPath("ftlc", InheritedPath());
    if (!p.empty()) return p;
    #ifdef _WIN32
        auto base = getenv("LOCALAPPDATA");
        p = cat(base ? base : "", "\\ftlc\\bin\\ftlc.exe");
    #else
        auto base = getenv("HOME");
        p = cat(base ? base : "", "/.ftlc/bin/ftlc");
    #endif
    return IsProgramFile(p) ? p : "";
}

// The C toolchain to build with: the one `request` asks for (a name: msvc,
// clang-cl, clang, gcc, ftlc, cc; or a path), else GOOSE_CC, else `cc` in
// GOOSE_HOME/config, else the first found on this machine (the order in
// docs/command_line.md §3), which is never ftlc. False, with `why`
// saying what was looked for, when there is none.
inline bool FindToolchain(string request, Toolchain &out, string &why,
                          [[maybe_unused]] bool refresh = false) {
    // Visual Studio's environment takes a second or two to set up the first time.
    ProgressStep step("finding the C compiler");
    string how = "--cc";
    if (request.empty()) {
        if (auto env = getenv("GOOSE_CC"); env && *env) {
            request = env;
            how = "GOOSE_CC";
        }
    }
    if (request.empty()) {
        bool found;
        auto cfg = LoadBuildFile(cat(GooseHome(), "/config"), found);
        if (found) {
            cfg.CheckKeys({ "cc" });
            request = cfg.Str("cc");
            how = "GOOSE_HOME/config";
        }
    }
    auto lowered = request;
    for (auto &c : lowered) c = (char)tolower((unsigned char)c);
    auto bypath = request.find_first_of("/\\") != string::npos ||
                  (lowered.size() > 4 && lowered.compare(lowered.size() - 4, 4, ".exe") == 0);
    if (!request.empty() && bypath) {
        if (!IsProgramFile(request)) {
            why = PathExists(request)
                ? cat("cannot start the C compiler ", request, " (", how, "): expected an executable file")
                : cat("the C compiler ", request, " (", how, ") is not there");
            return false;
        }
        auto base = LowerNoExe(BaseName(request));
        if (base == "cl" || base == "clang-cl") {
            #ifdef _WIN32
                if (base == "cl" && FindOnPath("cl").empty()) ImportVcvars(refresh);
            #endif
            out = MsvcStyle(base == "cl" ? "msvc" : base, request, how);
        } else {
            out = GccStyle(request, how);
        }
        return true;
    }
    auto name = request;
    if (name == "cl") name = "msvc";
    auto wanted = [&](const char *n) { return name.empty() || name == n; };
    if (name == "ftlc") {
        if (auto p = FtlcPath(); !p.empty()) {
            out = GccStyle(p, how, "ftlc");
            return true;
        }
        why = cat("cannot find the C compiler ftlc (", how, ") on PATH or where its installer puts it");
        return false;
    }
    #ifdef _WIN32
        if (wanted("msvc")) {
            if (auto cl = FindOnPath("cl", InheritedPath()); !cl.empty()) {
                out = MsvcStyle("msvc", cl, "on PATH");
                return true;
            }
        }
        if (wanted("clang-cl")) {
            if (auto p = VsLlvmTool("clang-cl"); !p.empty()) {
                out = MsvcStyle("clang-cl", p, "in Visual Studio");
                return true;
            }
            if (auto p = FindOnPath("clang-cl", InheritedPath()); !p.empty()) {
                out = MsvcStyle("clang-cl", p, "on PATH");
                return true;
            }
        }
        if (wanted("clang")) {
            if (auto p = FindOnPath("clang", InheritedPath()); !p.empty()) {
                out = GccStyle(p, "on PATH", "clang");
                return true;
            }
            if (auto p = VsLlvmTool("clang"); !p.empty()) {
                out = GccStyle(p, "in Visual Studio", "clang");
                return true;
            }
            // Where the LLVM installer puts it, which it leaves off PATH unless asked to.
            if (auto pf = getenv("ProgramFiles")) {
                auto p = cat(pf, "\\LLVM\\bin\\clang.exe");
                if (IsProgramFile(p)) {
                    out = GccStyle(p, "in Program Files\\LLVM", "clang");
                    return true;
                }
            }
        }
        if (wanted("msvc")) {
            // cl through vcvars64.bat, which also brings link, the headers
            // and the libraries: the one path that takes a second to find.
            if (ImportVcvars(refresh)) {
                if (auto cl = FindOnPath("cl"); !cl.empty()) {
                    out = MsvcStyle("msvc", cl, "in Visual Studio (vcvars64)");
                    return true;
                }
            }
        }
        if (wanted("gcc")) {
            if (auto p = FindOnPath("gcc", InheritedPath()); !p.empty()) {
                out = GccStyle(p, "on PATH", "gcc");
                return true;
            }
        }
        if (wanted("cc")) {
            if (auto p = FindOnPath("cc", InheritedPath()); !p.empty()) {
                out = GccStyle(p, "on PATH");
                return true;
            }
        }
        if (!name.empty() && name != "msvc" && name != "clang-cl" && name != "clang" &&
            name != "gcc" && name != "cc") {
            why = cat("unknown C compiler name ", request, " (", how,
                      "): the names are msvc, clang-cl, clang, gcc, ftlc and cc, or give a path");
            return false;
        }
        why = name.empty()
            ? "cannot find a C compiler (looked for cl, clang-cl and clang on PATH and in "
              "Visual Studio, for clang in Program Files\\LLVM, and for gcc and cc on PATH); "
              "install Visual Studio with C++ or LLVM, or set GOOSE_CC"
            : cat("cannot find the C compiler ", request, " (", how, ") on PATH or in Visual Studio");
        return false;
    #else
        for (auto n : { "cc", "gcc", "clang" }) {
            if (!wanted(n)) continue;
            if (auto p = FindOnPath(n); !p.empty()) {
                // A `cc` is whatever it turns out to be; gcc and clang by
                // name are what they say.
                out = GccStyle(p, "on PATH", string(n) == "cc" ? "" : n);
                return true;
            }
        }
        if (!name.empty() && name != "clang" && name != "gcc" && name != "cc") {
            why = cat("unknown C compiler name ", request, " (", how,
                      "): the names are clang, gcc, ftlc and cc, or give a path");
            return false;
        }
        why = name.empty()
            ? "cannot find a C compiler (looked for cc, gcc and clang on PATH); install one, "
              "or set GOOSE_CC"
            : cat("cannot find the C compiler ", request, " (", how, ") on PATH");
        return false;
    #endif
}

// Directories where the Vulkan SDK installs spirv-opt, when VULKAN_SDK is set
// (or under C:/VulkanSDK/<version>/Bin on Windows, newest version first).
inline vector<string> VulkanSdkBinDirs() {
    vector<string> dirs;
    if (auto env = getenv("VULKAN_SDK"); env && *env) {
        dirs.push_back(cat(env, "/Bin"));
        dirs.push_back(cat(env, "/bin"));
    }
    #ifdef _WIN32
        std::error_code ec;
        vector<string> vers;
        for (auto &e : filesystem::directory_iterator("C:/VulkanSDK", ec)) {
            if (e.is_directory(ec)) vers.push_back(e.path().generic_string());
        }
        std::sort(vers.begin(), vers.end(), std::greater<>());
        for (auto &v : vers) dirs.push_back(cat(v, "/Bin"));
    #endif
    return dirs;
}

// Optional spirv-opt (SPIRV-Tools / Vulkan SDK) for optimizing embedded SPIR-V
// during `goose build`. GOOSE_SPIRV_OPT overrides discovery ("0", "off", "none"
// or "false" disables it); otherwise PATH and VULKAN_SDK are searched.
inline ToolInfo FindSpirvOpt() {
    ToolInfo t;
    if (auto env = getenv("GOOSE_SPIRV_OPT"); env && *env) {
        string v = env;
        string lower = v;
        for (auto &c : lower) c = (char)tolower((unsigned char)c);
        if (lower == "0" || lower == "off" || lower == "none" || lower == "false") return t;
        t.path = FindOnPath(v);
        if (!t.path.empty()) t.version = ToolVersion(t.path, { "--version" });
        return t;
    }
    return FindTool("spirv-opt", VulkanSdkBinDirs());
}

// Everything `goose toolchain` reports: the C toolchain, cmake, git and optional spirv-opt.
inline Tools FindTools(const string &ccrequest, bool refresh = false) {
    Tools t;
    t.home = GooseHome();
    t.havecc = FindToolchain(ccrequest, t.cc, t.ccwhy, refresh);
    #ifdef _WIN32
        t.cmake = FindTool("cmake", VsCmakeDirs());
    #else
        t.cmake = FindTool("cmake");
    #endif
    t.git = FindTool("git");
    t.spirv_opt = FindSpirvOpt();
    return t;
}

// What `goose toolchain` prints: for people, or as JSON for scripts.
// `builtin` names the modules whose packages are compiled into this
// compiler (builtin.h), for the runners to know what runs without a build.
inline string ToolsReport(const Tools &t, bool json, const vector<string> &builtin) {
    string s;
    if (json) {
        auto q = [](const string &v) {
            string out;
            JsonQuote(out, v);
            return out;
        };
        auto tool = [&](const ToolInfo &ti) {
            return ti.path.empty() ? string("null")
                 : cat("{\"path\": ", q(ti.path), ", \"version\": ", q(ti.version), "}");
        };
        s += "{\n";
        if (t.havecc) {
            auto &c = t.cc;
            Append(s, "  \"cc\": {\"name\": ", q(c.name), ", \"style\": ", q(c.style),
                   ", \"path\": ", q(c.cc), ", \"cxx\": ", q(c.cxx),
                   ", \"version\": ", q(c.version), ", \"desc\": ", q(c.desc),
                   ", \"id\": ", q(c.id), ", \"how\": ", q(c.how), "},\n");
        } else {
            Append(s, "  \"cc\": null,\n  \"cc_error\": ", q(t.ccwhy), ",\n");
        }
        Append(s, "  \"cmake\": ", tool(t.cmake), ",\n  \"git\": ", tool(t.git),
               ",\n  \"spirv_opt\": ", tool(t.spirv_opt), ",\n");
        s += "  \"builtin\": [";
        for (size_t i = 0; i < builtin.size(); i++) Append(s, i ? ", " : "", q(builtin[i]));
        Append(s, "],\n  \"home\": ", q(t.home), "\n}\n");
        return s;
    }
    if (t.havecc) {
        Append(s, "C compiler:   ", t.cc.desc, ", found ", t.cc.how, "\n              ", t.cc.cc, "\n");
        Append(s, "C++ compiler: ", t.cc.cxx.empty() ? "none" : t.cc.cxx, "\n");
        Append(s, "style:        ", t.cc.style, "\nid:           ", t.cc.id, "\n");
    } else {
        Append(s, "C compiler:   ", t.ccwhy, "\n");
    }
    auto tool = [&](const char *name, const ToolInfo &ti, const char *missing = "not found on PATH") {
        Append(s, name, ti.path.empty() ? string(missing)
                                              : cat(ti.path, " (", ti.version, ")"), "\n");
    };
    tool("cmake:        ", t.cmake);
    tool("git:          ", t.git);
    tool("spirv-opt:    ", t.spirv_opt, "not found (optional, from Vulkan SDK)");
    string mods;
    for (auto &m : builtin) Append(mods, mods.empty() ? "" : ", ", m);
    Append(s, "built in:     ", mods.empty() ? "no packages" : mods, "\n");
    Append(s, "GOOSE_HOME:   ", t.home, "\n");
    return s;
}

}  // namespace goose
