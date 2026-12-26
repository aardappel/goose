// Goose compiler — `goose build` (docs/design/packages.md §6): the C the
// compiler wrote, the runtime object and the native modules' response files,
// compiled and linked into an executable by the toolchain of toolchain.h.
// Intermediates live under GOOSE_HOME; the executable lands beside the root
// source unless -o says otherwise.
#pragma once

namespace goose {

// In main.cpp: the runtime's text hash, the runtime object's C, a path's directory and the
// running compiler's path.
string RuntimeVersion();
string RuntimeObjectSource();
string DirOf(const string &path);
string ExePath(const char *argv0);

struct BuildOptions {
    bool debug = false;       // --debug: GS_DEBUG=1, debug information, no C optimization
    bool verbose = false;     // -v: print every command and what it prints
    bool dryrun = false;      // --dry-run: print the commands and run nothing
    bool standalone = false;  // --standalone: no runtime object
    bool shared = false;      // --shared: build a self-contained shared library
    string exe;               // -o: the executable/library; "" puts it beside the root source
    int simdmin = 0;          // --simd: the instruction-set level the program's C is built for
};

inline string AbsolutePath(const string &path) {
    std::error_code ec;
    auto abs = filesystem::absolute(filesystem::path(path), ec);
    return ec ? path : abs.lexically_normal().string();
}

// GOOSE_HOME/build/prog/<stem>-<hash of the root's absolute path>/: where a
// program's C, objects and logs go.
inline string ProgramBuildDir(const string &rootfile) {
    auto abs = AbsolutePath(rootfile);
    #ifdef _WIN32
        for (auto &c : abs) c = (char)tolower((unsigned char)c);   // One directory per file, however spelled.
    #endif
    return cat(GooseHome(), "/build/prog/", PathStem(rootfile), "-", Hex8(abs));
}

// Runs the toolchain's commands, printing them as -v and --dry-run ask, and
// a failed one with what it printed.
struct Builder {
    const Toolchain &tc;
    const BuildOptions &opts;
    FILE *msgs;

    // The compile flags of both styles: optimization, or debug information
    // and none of it, then the toolchain's own cflags. Defines go into the C
    // itself (main.cpp), never here.
    vector<string> CFlags() const {
        vector<string> f;
        if (tc.style == "msvc") {
            f = { "/nologo" };
            if (opts.debug) f.push_back("/Od"), f.push_back("/Zi");
            else f.push_back("/O2");
        } else if (opts.debug) {
            f = { "-O0", "-g" };
        } else {
            f = { "-O2" };
        }
        for (auto &c : tc.cflags) f.push_back(c);
        return f;
    }

    // What builds the program's own C for --simd's level, where that is
    // above the target's: the features the runtime asks a CPU for at that
    // level (runtime.h, gs_simd_detect), which are also what a version of a
    // function at that level is compiled with. MSVC has one switch for
    // them. The runtime object and the packages' native parts stay at the
    // target's baseline, which links with any level.
    vector<string> SimdFlags() const {
        vector<string> f;
        #if defined(_M_X64) || defined(__x86_64__)
            if (opts.simdmin < 1) return f;
            if (tc.name == "msvc") return { opts.simdmin >= 2 ? "/arch:AVX512" : "/arch:AVX2" };
            vector<const char *> features = { "avx2", "fma", "bmi", "bmi2", "lzcnt", "popcnt" };
            if (opts.simdmin >= 2)
                features.insert(features.end(),
                                { "avx512f", "avx512bw", "avx512cd", "avx512dq", "avx512vl" });
            // clang-cl takes clang's own options behind /clang:.
            for (auto x : features) f.push_back(cat(tc.style == "msvc" ? "/clang:-m" : "-m", x));
        #endif
        return f;
    }

    // The system libraries a program links beyond the C library, in the cc
    // style: none on Windows, where they live in the C runtime.
    vector<string> SystemLibs() const {
        #ifdef _WIN32
            return {};
        #else
            if (tc.style == "msvc") return {};
            vector<string> libs = { "-lm", "-pthread" };
            #ifdef __linux__
                // dlopen, for the runtime's dynamic externs: in libdl before
                // glibc 2.34, and in libc since, where the archive left
                // behind is empty.
                libs.push_back("-ldl");
            #endif
            return libs;
        #endif
    }

    // Runs `argv`, `what` being what it does ("compiling the runtime"), with
    // its output kept in `logfile`. False when it failed, after saying so.
    bool Run(const vector<string> &argv, const string &what, const string &logfile,
             bool parallel = false) const {
        if (opts.dryrun) {
            fprintf(msgs, "%s\n", CommandLineText(argv).c_str());
            return true;
        }
        ProcessResult r;
        if (parallel) {
            if (opts.verbose) ProgressPrint(CommandLineText(argv));
            // ProgressStep is a stack, not a collection of independent jobs.
            // Keep one parent step and print each worker's verbose output
            // together rather than mixing pieces of different diagnostics.
            r = RunProcess(argv, "", false, false);
            if (opts.verbose && !r.output.empty())
                ProgressPrint(cat(what, ":\n", r.output));
        } else {
            if (opts.verbose) fprintf(msgs, "%s\n", CommandLineText(argv).c_str());
            fflush(msgs);
            ProgressStep step(what);
            r = RunProcess(argv, "", opts.verbose);
        }
        if (!logfile.empty()) WriteFileMakingDirs(logfile, r.output);
        if (r.started && r.code == 0) return true;
        auto msg = cat(what, " failed", r.started ? cat(" (exit ", r.code, ")") : string(), ":\n    ",
                       CommandLineText(argv), "\n");
        if (!opts.verbose) msg += r.output;
        if (!logfile.empty())
            Append(msg, msg.back() == '\n' ? "" : "\n", "(the output is in ", logfile, ")");
        ProgressPrint(msg);
        return false;
    }

    // A system library by name, as the style's linker takes it.
    string LibFlag(const string &lib) const {
        return tc.style == "msvc" ? cat(lib, ".lib") : cat("-l", lib);
    }

    // Whether CompileObject's `depfile` is MSVC's JSON (/sourceDependencies),
    // not make's rule: cl's, where clang-cl writes make's through /clang:.
    bool DepFileIsJson() const { return tc.style == "msvc" && tc.name != "clang-cl"; }

    // Compiles the C file `src` to the object `obj`, with `extra` flags
    // (a package's includes and defines) after the usual ones. With a
    // `depfile`, the compiler writes there the files it read besides `src`
    // (its headers, and any file it #includes): make's rule, or MSVC's JSON
    // as DepFileIsJson says.
    bool CompileObject(const string &src, const string &obj, const string &what,
                       const string &logfile, const vector<string> &extra = {},
                       const string &depfile = "", bool parallel = false) const {
        vector<string> argv = { tc.cc };
        for (auto &f : CFlags()) argv.push_back(f);
        for (auto &f : extra) argv.push_back(f);
        if (!depfile.empty()) {
            if (DepFileIsJson()) {
                argv.push_back("/sourceDependencies");
                argv.push_back(depfile);
            } else if (tc.style == "msvc") {
                argv.push_back("/clang:-MMD");
                argv.push_back(cat("/clang:-MF", depfile));
            } else {
                argv.push_back("-MMD");
                argv.push_back("-MF");
                argv.push_back(depfile);
            }
        }
        if (tc.style == "msvc") {
            argv.push_back("/c");
            argv.push_back(src);
            argv.push_back(cat("/Fo:", obj));
            if (opts.debug) argv.push_back(cat("/Fd:", obj, ".pdb"));
        } else {
            argv.push_back("-c");
            argv.push_back(src);
            argv.push_back("-o");
            argv.push_back(obj);
        }
        return Run(argv, what, logfile, parallel);
    }

    // Links `objects` and the system libraries `libs` (LibFlag spellings)
    // into the shared library `out`, with `builddir` taking the
    // intermediates: a package's JIT library.
    bool LinkShared(const vector<string> &objects, const vector<string> &libs, const string &out,
                    const string &builddir, const string &logfile, const string &what) const {
        vector<string> argv = { tc.cc };
        if (tc.style == "msvc") {
            argv.push_back("/nologo");
            argv.push_back("/LD");
            argv.push_back(cat("/Fe:", out));
            argv.push_back(cat("/Fo:", builddir, "/"));
            for (auto &o : objects) argv.push_back(o);
            for (auto &l : libs) argv.push_back(l);
        } else {
            argv.push_back("-shared");
            for (auto &o : objects) argv.push_back(o);
            argv.push_back("-o");
            argv.push_back(out);
            for (auto &l : libs) argv.push_back(l);
            for (auto &l : SystemLibs()) argv.push_back(l);
        }
        return Run(argv, what, logfile);
    }

    // Compiles `src` and links it with `objects` and the response files
    // `rsps` into `exe`, with `builddir` taking the intermediates: an
    // executable, or with --shared a shared library, whose C holds the
    // runtime (a shared build is standalone) and whose package objects are
    // position independent already (native.h).
    bool Link(const string &src, const vector<string> &objects, const vector<string> &rsps,
              const string &exe, const string &builddir, const string &logfile) const {
        vector<string> argv = { tc.cc };
        for (auto &f : CFlags()) argv.push_back(f);
        if (!src.empty()) for (auto &f : SimdFlags()) argv.push_back(f);
        if (tc.style == "msvc") {
            if (opts.shared) argv.push_back("/LD");
            // clang-cl ignores cl's /F.
            else argv.push_back(tc.name == "clang-cl" ? "/clang:-Wl,/STACK:67108864" : "/F67108864");
            argv.push_back(cat("/Fe:", exe));
            if (!src.empty()) argv.push_back(cat("/Fo:", builddir, "/"));
            if (opts.debug) argv.push_back(cat("/Fd:", builddir, "/", PathStem(exe), ".pdb"));
            if (!src.empty()) argv.push_back(src);
            for (auto &o : objects) argv.push_back(o);
            for (auto &r : rsps) argv.push_back(cat("@", r));
        } else {
            if (opts.shared) {
                // Not on Windows, where clang rejects the flag for its
                // target (the code is position independent regardless).
                #ifndef _WIN32
                    argv.push_back("-fPIC");
                #endif
                argv.push_back("-shared");
                #ifdef __linux__
                    // A host linked by path must record the library's name,
                    // not its build directory. -Xlinker keeps commas in it.
                    argv.push_back("-Xlinker");
                    argv.push_back("-soname");
                    argv.push_back("-Xlinker");
                    argv.push_back(filesystem::path(exe).filename().string());
                #endif
                // ld64 otherwise takes the library's install name from -o
                // as written, often a relative path, which a host linked
                // against it records and dyld then reads against the
                // current folder. @rpath lets the host say where to look.
                #ifdef __APPLE__
                    argv.push_back(cat("-Wl,-install_name,@rpath/", BaseName(exe)));
                #endif
            } else {
                #ifdef _WIN32
                    auto r = opts.dryrun ? ProcessResult {} : RunProcess({ tc.cc, "-dumpmachine" });
                    argv.push_back(r.output.find("msvc") != string::npos
                                       ? "-Wl,/STACK:67108864"
                                       : "-Wl,--stack,67108864");
                #elif defined(__APPLE__)
                    argv.push_back("-Wl,-stack_size,0x4000000");
                #endif
            }
            if (!src.empty()) argv.push_back(src);
            for (auto &o : objects) argv.push_back(o);
            argv.push_back("-o");
            argv.push_back(exe);
            for (auto &r : rsps) argv.push_back(cat("@", r));
            for (auto &l : SystemLibs()) argv.push_back(l);
        }
        return Run(argv, cat("building ", exe), logfile);
    }
};

// The runtime object for this toolchain and configuration, compiled from
// `goose --emit-runtime`'s C on first use: GOOSE_HOME/build/runtime/<runtime
// hash>/<toolchain id>-<config>/goose_runtime.o. "" when it could not be
// built, after the builder said why.
inline string RuntimeObject(const Builder &b) {
    auto dir = cat(GooseHome(), "/build/runtime/", RuntimeVersion(), "/", b.tc.id, "-",
                   b.opts.debug ? "debug" : "release");
    auto obj = cat(dir, "/goose_runtime.", b.tc.style == "msvc" ? "obj" : "o");
    if (PathExists(obj) && !b.opts.dryrun) return obj;
    auto src = cat(dir, "/goose_runtime.c");
    auto log = cat(dir, "/cc.log");
    if (b.opts.dryrun) {
        b.CompileObject(src, obj, "compiling the runtime", log);
        return obj;
    }
    std::error_code ec;
    filesystem::create_directories(filesystem::path(dir), ec);
    if (ec) throw CompileError { cat("cannot create ", dir, ": ", ec.message()) };
    // Every first build shares these paths. Wait before writing the source
    // or invoking the compiler, then recheck what the previous builder left.
    FileLock lock(cat(dir, "/build.lock"), "waiting for another goose compiling the runtime");
    if (PathExists(obj)) return obj;
    ProgressStep step(cat("compiling the runtime for ", b.tc.desc), true);
    if (!WriteFileMakingDirs(src, RuntimeObjectSource()))
        throw CompileError { cat("cannot write ", src) };
    // A failed or interrupted compiler may leave a partial object. Only a
    // successful compile publishes the name readers use, by atomic rename.
    auto tmp = cat(dir, "/goose_runtime.tmp.", b.tc.style == "msvc" ? "obj" : "o");
    filesystem::remove(filesystem::path(tmp), ec);
    if (ec) throw CompileError { cat("cannot remove ", tmp, ": ", ec.message()) };
    if (!b.CompileObject(src, tmp, "compiling the runtime", log)) return "";
    ec = RenamePath(tmp, obj);
    if (ec) throw CompileError { cat("cannot publish ", obj, ": ", ec.message()) };
    return obj;
}

inline string BuildOutput(const string &rootfile, const BuildOptions &opts, const string &output) {
    if (!opts.exe.empty()) return opts.exe;
    auto stem = output.empty() ? PathStem(rootfile) : output;
    if (opts.shared) {
        #ifdef _WIN32
            return cat(DirOf(rootfile), stem, ".dll");
        #elif defined(__APPLE__)
            return cat(DirOf(rootfile), "lib", stem, ".dylib");
        #else
            return cat(DirOf(rootfile), "lib", stem, ".so");
        #endif
    }
    auto exe = cat(DirOf(rootfile), stem);
    #ifdef _WIN32
        if (!exe.ends_with(".exe")) exe += ".exe";
    #endif
    return exe;
}

// What `goose build` does once the compiler has written the program's C to
// `cfiles` in `builddir`: finds the runtime object for the toolchain `tc`,
// which built the native parts whose response files are `nativersps`
// (native.h and builtin.h, found by the caller) in link order, a package's
// before the packages it requires and the program's own C first of all, and
// links the executable, or with --shared the shared library (lib<stem>.so,
// lib<stem>.dylib or <stem>.dll), named by -o, the program's sidecar
// (`output`) or the root file. The exit code.
inline int BuildExecutable(const string &rootfile, const string &cfile,
                           const vector<string> &cfiles, const string &builddir,
                           const Toolchain &tc, const BuildOptions &opts, FILE *msgs,
                           const vector<string> &nativersps, const string &output) {
    Builder b { tc, opts, msgs };
    vector<string> objects;
    if (!opts.standalone) {
        auto obj = RuntimeObject(b);
        if (obj.empty()) return 1;
        objects.push_back(obj);
    }
    auto exe = BuildOutput(rootfile, opts, output);
    if (!opts.dryrun) {
        std::error_code ec;
        auto exedirpath = filesystem::path(exe).parent_path();
        if (!exedirpath.empty()) filesystem::create_directories(exedirpath, ec);
    }
    string src = cfile;
    if (cfiles.size() > 1) {
        // Each generated C unit gets its own object and log. Bound the
        // concurrent compiler invocations, and only link after all succeed.
        vector<string> unitobjects;
        const char *ext = b.tc.style == "msvc" ? ".obj" : ".o";
        for (auto &c : cfiles) unitobjects.push_back(cat(c, ext));
        vector<char> ok(cfiles.size(), 0);
        vector<exception_ptr> errors(cfiles.size());
        auto compile = [&](size_t i) {
            try {
                ok[i] = b.CompileObject(cfiles[i], unitobjects[i],
                                        cat("compiling ", cfiles[i]), cat(unitobjects[i], ".log"),
                                        b.SimdFlags(), "", true);
            } catch (...) {
                errors[i] = current_exception();
            }
        };
        if (opts.dryrun) {
            for (size_t i = 0; i < cfiles.size(); i++) compile(i);
        } else {
            ProgressStep step(cat("compiling ", cfiles.size(), " C units"));
            atomic<size_t> next { 0 };
            auto workers = min(cfiles.size(), (size_t)max(1u, thread::hardware_concurrency()));
            vector<thread> jobs;
            jobs.reserve(workers);
            for (size_t i = 0; i < workers; i++) jobs.emplace_back([&] {
                for (;;) {
                    auto j = next.fetch_add(1);
                    if (j >= cfiles.size()) break;
                    compile(j);
                }
            });
            for (auto &job : jobs) job.join();
        }
        for (auto &error : errors) if (error) rethrow_exception(error);
        if (std::find(ok.begin(), ok.end(), (char)0) != ok.end()) return 1;
        objects.insert(objects.begin(), unitobjects.begin(), unitobjects.end());
        src.clear();
    }
    if (!b.Link(src, objects, nativersps, exe, builddir, cat(builddir, "/cc.log"))) return 1;
    if (!opts.dryrun) fprintf(msgs, "built %s\n", exe.c_str());
    return 0;
}

}  // namespace goose
