// Goose compiler — driver. Includes establish the project-wide header order.

#include "includes.h"
#include "build_paths.h"   // GOOSE_STDLIB_PATH
#include "utils.h"
#include "small_vector.h"
#include "flat_map.h"
#include "lexer.h"
#include "ast.h"
#include "dump.h"
#include "builtins.h"
#include "clone.h"
#include "parser.h"
#include "resolve.h"
#include "gfx.h"
#include "typecheck.h"
#include "typecheck_types.h"
#include "typecheck_exprs.h"
#include "typecheck_expansion.h"
#include "typecheck_flow.h"
#include "typecheck_fill.h"
#include "typecheck_linear.h"
#include "typecheck_coro.h"
#include "typecheck_calls.h"
#include "typecheck_builtins.h"
#include "typecheck_nodes.h"
#include "optimize.h"
#include "optimize_basecase.h"
#include "optimize_tre.h"
#include "optimize_loops.h"
#include "optimize_reassoc.h"
#include "bce.h"
#include "loopdep.h"
#include "codegen_deadloops.h"
#include "codegen.h"
#include "codegen_types.h"
#include "codegen_frames.h"
#include "codegen_values.h"
#include "codegen_construct.h"
#include "codegen_stmts.h"
#include "codegen_calls.h"
#include "codegen_builtins.h"
#include "codegen_render.h"
#include "codegen_emit.h"
#include "codegen_stacks.h"
#include "codegen_merge.h"
#include "codegen_coro.h"
#include "codegen_spmd.h"
#include "codegen_nodes.h"
#include "runtime_inline.h"
#include "process.h"
#include "jit.h"
#include "progress.h"
#include "buildfile.h"
#include "json.h"
#include "claims.h"
#include "claims_since.h"
#include "codegen_debugmap.h"
#include "toolchain.h"
#include "builtin.h"
#include "build.h"
#include "packages.h"
#include "native.h"
#include "format.h"
#include "lsp_rpc.h"
#include "lsp_analysis.h"
#include "lsp_workspace.h"
#include "lsp_features.h"
#include "lsp_editing.h"
#include "lsp_hover_builtin.h"
#include "lsp.h"

namespace goose {

// In version.cpp: the compiler's version, as the build found it.
const char *CompilerVersion();

string DirOf(const string &path) {
    auto pos = path.find_last_of("/\\");
    return pos == string::npos ? "" : path.substr(0, pos + 1);
}

string ExePath(const char *argv0);

static bool FileExists(const string &path) {
    auto f = fopen(path.c_str(), "rb");
    if (f) fclose(f);
    return f != nullptr;
}

// A path split on either separator, with "." and cancelled "x/.." dropped. A
// path with a leading separator keeps a leading empty component ("/a" ->
// {"", "a"}), so two rooted paths share it and a rooted and a relative one
// never do; "" and "./" are the relative {}.
static vector<string> PathParts(const string &path) {
    vector<string> parts;
    string cur;
    for (size_t i = 0; i <= path.size(); i++) {
        auto c = i < path.size() ? path[i] : '/';
        if (c != '/' && c != '\\') { cur += c; continue; }
        if (i == 0 && i < path.size()) parts.push_back(cur);
        else if (cur == "." || cur.empty()) {}
        else if (cur == ".." && !parts.empty() && parts.back() != "..") parts.pop_back();
        else parts.push_back(cur);
        cur.clear();
    }
    return parts;
}

// `path` as reached from `dir`. Returns it unchanged where no relative path
// exists or one cannot be computed by name alone: an absolute path against a
// relative directory or the other way round, two absolute paths under
// different Windows drives, or a leftover ".." that only the filesystem could
// resolve.
string RelativeTo(const string &path, const string &dir) {
    auto p = PathParts(path), d = PathParts(dir);
    if (p.empty()) return path;
    auto updir = [](const vector<string> &parts) {
        for (auto &part : parts) if (part == "..") return true;
        return false;
    };
    if (updir(p) || updir(d)) return path;
    // A leading "" (rooted) or "C:" (drive) both sit in the first component.
    auto rooted = [](const vector<string> &parts) {
        return !parts.empty() && (parts[0].empty() || parts[0].back() == ':');
    };
    if (rooted(p) != rooted(d)) return path;
    if (rooted(p) && p[0] != d[0]) return path;
    // The last component of `path` is the file itself, never a shared directory.
    size_t i = 0;
    while (i + 1 < p.size() && i < d.size() && p[i] == d[i]) i++;
    string rel;
    for (size_t up = i; up < d.size(); up++) rel += "../";
    for (; i < p.size(); i++) {
        rel += p[i];
        if (i + 1 < p.size()) rel += '/';
    }
    return rel;
}

// Where the standard library lives (§11.1): an explicit --stdlib or
// GOOSE_STDLIB, else a `stdlib/` directory found by walking up from the
// executable (a release's, or the source tree's for a build inside it), else
// the one CMake was configured with (GOOSE_STDLIB_PATH: the source tree's, or
// a package's install location). A directory more than one of those name is
// in the list once, as the first named it. The list ends at the first that
// holds std.goose: that is a whole standard library, and its modules import
// one another, so taking one from another library would load that one too.
vector<string> StdlibDirs(const string &stdlibdir, const string &exe) {
    vector<string> cands;
    if (!stdlibdir.empty()) cands.push_back(cat(stdlibdir, "/"));
    if (auto env = getenv("GOOSE_STDLIB")) cands.push_back(cat(env, "/"));
    auto exedir = DirOf(exe);
    cands.push_back(cat(exedir, "stdlib/"));
    cands.push_back(cat(exedir, "../stdlib/"));
    cands.push_back(cat(exedir, "../../stdlib/"));
    cands.push_back(cat(exedir, "../../../stdlib/"));
    #ifdef GOOSE_INSTALL_STDLIB_PATH
        cands.push_back(cat((filesystem::path(exedir) / GOOSE_INSTALL_STDLIB_PATH).generic_string(), "/"));
    #endif
    #ifdef GOOSE_STDLIB_PATH
        if (*GOOSE_STDLIB_PATH) cands.push_back(cat(GOOSE_STDLIB_PATH, "/"));
    #endif
    cands.push_back("stdlib/");
    vector<string> dirs;
    set<string> seen;
    for (auto &dir : cands) {
        std::error_code ec;
        auto canon = filesystem::weakly_canonical(filesystem::path(dir), ec);
        // Normalized: its files' paths are what diagnostics and runtime errors print.
        if (seen.insert(ec ? dir : canon.string()).second)
            dirs.push_back(filesystem::path(dir).lexically_normal().generic_string());
        if (filesystem::exists(cat(dir, "std.goose"), ec)) break;
    }
    return dirs;
}

// A package the root file declared with `import name from "source";`
// (spec §11.1).
struct DeclaredPackage {
    PackageSource source;
    int pkg = 0;             // Its index in Ast::packages.
    int line = 0;            // Where the root declared it.
};

// An error at an import in the file named `file`: over the whole `import ...;`.
static Diagnostic ImportDiagnostic(const string &file, const Import &imp, const string &msg) {
    Diagnostic d;
    d.where = LocOf(imp.line);
    if (imp.end.line > 0) {
        d.where.endline = imp.end.line;
        d.where.endcol = imp.end.col;
    }
    d.message = msg;
    d.text = RenderDiagnostic(d, file, {});
    return d;
}

[[noreturn]] static void ImportError(const string &file, const Import &imp, const string &msg) {
    auto d = ImportDiagnostic(file, imp, msg);
    throw CompileError { d.text, { d } };
}

// Parses a root file and, transitively, everything it imports (each file once).
// `import a.b;` resolves relative to the importing file's package root (§11.1):
// the root file's directory for the program's own files, a library's
// directory for its modules; then as a module of a package the root
// declared; then in the standard library. `import .a.b;` resolves relative to
// the importing file's directory. `import name from "source";` declares a
// package in the root file and is a requirement anywhere else, which the
// root's declaration must satisfy (spec §11.1). A file's
// text comes from `sources` where that has it (SourceProvider, utils.h),
// else from disk. `exedir` is the compiler's directory, where a release
// keeps the packages compiled into it. An import that fails is reported
// at the import (Ast::Report), and the program goes on without what it
// would have loaded: the names it would have declared are unknown where
// they are used.
void ParseProgram(Ast &ast, const string &rootpath, const vector<string> &stdlibdirs,
                  const string &exedir, const SourceProvider &sources = {}) {
    auto available = [&](const string &path) {
        return (sources && sources(path)) || FileExists(path);
    };
    // The program is package 0; a standard library directory becomes a
    // package the first time a module in it is reached.
    auto rootdir = DirOf(rootpath);
    ast.packages.push_back(Package { PathStem(rootpath), rootdir, false });
    LoadSidecar(ast.packages[0], true);
    auto stdlibpkg = [&](const string &dir) {
        for (size_t i = 0; i < ast.packages.size(); i++)
            if (ast.packages[i].stdlib && ast.packages[i].root == dir) return (int)i;
        ast.packages.push_back(Package { "stdlib", dir, true });
        return (int)ast.packages.size() - 1;
    };
    map<string, DeclaredPackage> declared;
    // A package is its directory: every .goose file under its root is its
    // own, and its native part is built in a directory named by that root.
    // Two packages cannot share one; the program can share its root with one.
    auto checkroot = [&](const string &name, const string &root) {
        for (size_t i = 1; i < ast.packages.size(); i++)
            if (!ast.packages[i].stdlib && ast.packages[i].root == root)
                throw CompileError { cat("the packages ", ast.packages[i].name, " and ", name,
                                         " have the same root, ", root,
                                         ": each package needs a directory of its own") };
    };
    // Loads a blessed package (§4.5) once, under its package name among the
    // declared ones: from where the compiler's build put it, or a release
    // beside the compiler, when it is compiled in, else from its source as a
    // declared package would be (a path in the table is relative to the
    // source tree the standard library is found in).
    auto loadblessed = [&](const BlessedEntry &be) -> int {
        auto it = declared.find(be.package);
        if (it != declared.end()) return it->second.pkg;
        auto builtin = BuiltinLookup(be.package);
        auto builtindir = builtin ? BuiltinSrcDir(*builtin, exedir) : string();
        PackageSource src;
        src.text = be.source;
        string root;
        if (builtin && PathExists(cat(builtindir, be.package, ".goose"))) {
            src.ispath = true;
            src.dir = root = builtindir;
        } else if (IsPathSource(be.source)) {
            auto rel = be.source.rfind("./", 0) == 0 ? be.source.substr(2) : be.source;
            for (auto &dir : stdlibdirs) {
                auto cand = cat(dir, "../", rel);
                if (PathExists(cat(cand, "/", be.package, ".goose"))) {
                    src.ispath = true;
                    src.dir = PackageDir(cand);
                    break;
                }
            }
            if (src.dir.empty())
                throw CompileError { cat("cannot find the blessed package ", be.package,
                                         " at ", be.source, " of the source tree") };
            root = PackageRoot(src, be.package);
        } else {
            src = ParsePackageSource(cat(be.source, "@", be.ref), "");
            root = PackageRoot(src, be.package);
        }
        checkroot(be.package, root);
        ast.packages.push_back(Package { be.package, root, false });
        auto &p = ast.packages.back();
        if (!src.ispath) p.cachekey = GitCacheKey(src);
        if (builtin && root == builtindir) p.builtin = BuiltinIndex(builtin);
        LoadSidecar(p, false);
        declared.emplace(be.package, DeclaredPackage { src, (int)ast.packages.size() - 1, 0 });
        return (int)ast.packages.size() - 1;
    };
    vector<pair<string, int>> queue = { { rootpath, 0 } };   // (path, its package).
    // Keep the first spelling for diagnostics and for every edge to the file.
    map<string, string> loaded = { { PathKey(rootpath), rootpath } };
    map<string, int> fileof;                 // Resolved path -> index in ast.sources.
    vector<vector<string>> importsof;        // Per source, the paths it imports.
    // An imported file's first import, where an error opening it is.
    map<string, pair<string, Import>> importedat;
    // The packages whose declaration, or blessed load, failed: what imports
    // them again was reported at that import.
    set<string> failedpkgs;
    while (!queue.empty()) {
        auto [path, pkg] = queue.back();
        queue.pop_back();
        auto contents = make_unique<string>();
        if (auto text = sources ? sources(path) : nullptr) {
            *contents = *text;
            StripBom(*contents);
        } else if (!LoadSource(path, *contents)) {
            auto it = importedat.find(path);
            if (it == importedat.end()) throw CompileError { cat("cannot open file: ", path) };
            ast.Report(ImportDiagnostic(it->second.first, it->second.second,
                                        cat("cannot open file: ", path)));
            continue;
        }
        auto fileidx = (int)ast.sources.size();
        ast.sources.emplace_back(path, std::move(contents));
        ast.filepkg.push_back(pkg);
        fileof[path] = fileidx;
        importsof.emplace_back();
        auto &[filename, source] = ast.sources.back();
        Parser parser(ast, filename, *source, fileidx);
        parser.ParseTop();
        // The root's package declarations are visible throughout the file.
        // Visit the imports in source order for diagnostics and global initialization.
        map<const Import *, string> declarationerrors;
        if (fileidx == 0) {
            for (auto &imp : parser.imports) {
                if (imp.source.empty() || failedpkgs.count(imp.path)) continue;
                try {
                    if (declared.count(imp.path))
                        throw CompileError { cat("the package ", imp.path, " is declared twice") };
                    auto src = ParsePackageSource(imp.source, rootdir);
                    auto root = PackageRoot(src, imp.path);
                    checkroot(imp.path, root);
                    ast.packages.push_back(Package { imp.path, root, false });
                    if (!src.ispath) ast.packages.back().cachekey = GitCacheKey(src);
                    LoadSidecar(ast.packages.back(), false);
                    declared.emplace(imp.path, DeclaredPackage { src, (int)ast.packages.size() - 1,
                                                                 imp.line.line });
                } catch (CompileError &e) {
                    declarationerrors.emplace(&imp, e.msg);
                    if (!declared.count(imp.path)) failedpkgs.insert(imp.path);
                }
            }
        }
        for (auto &imp : parser.imports) {
            // The package this import declares or loads, where it does.
            string pkgname;
            try {
                auto imppkg = pkg;
                string imppath;
                if (!imp.source.empty()) {
                    if (auto problem = declarationerrors.find(&imp); problem != declarationerrors.end())
                        ImportError(filename, imp, problem->second);
                    if (failedpkgs.count(imp.path)) continue;
                    pkgname = imp.path;
                    auto it = declared.find(imp.path);
                    if (fileidx == 0) {
                        imppkg = it->second.pkg;
                    } else {
                        auto src = ParsePackageSource(imp.source, DirOf(path));
                        // A requirement may also be satisfied by the blessed table.
                        if (it == declared.end())
                            if (auto be = BlessedLookup(imp.path); be && be->package == imp.path) {
                                loadblessed(*be);
                                it = declared.find(imp.path);
                            }
                        if (it == declared.end()) {
                            // A requirement the root does not satisfy: the error is
                            // the line to add there.
                            ImportError(filename, imp,
                                        cat(ast.packages[pkg].name, " needs the package ", imp.path,
                                            ": add\n    import ", imp.path, " from \"",
                                            SourceForRoot(src, rootdir), "\";\nto ", rootpath,
                                            " (packages are declared by the root file only)"));
                        } else if (!SameSource(it->second.source, src)) {
                            ImportError(filename, imp,
                                        cat(ast.packages[pkg].name, " needs the package ", imp.path,
                                            " from ", src.text, ", which ", rootpath, ":",
                                            it->second.line, " declared from a different source, ",
                                            it->second.source.text));
                        } else if (it->second.source.ref != src.ref) {
                            ast.Warn(LocOf(imp.line),
                                     cat(ast.packages[pkg].name, " needs the package ", imp.path,
                                         " at ", src.ref, ", which ", rootpath, ":", it->second.line,
                                         " declares at ", it->second.source.ref));
                        }
                        imppkg = it->second.pkg;
                        // What a package requires links after it (§5.5).
                        if (pkg != imppkg) {
                            auto &req = ast.packages[pkg].required;
                            if (std::find(req.begin(), req.end(), imppkg) == req.end())
                                req.push_back(imppkg);
                        }
                    }
                    imppath = cat(ast.packages[imppkg].root, imp.path, ".goose");
                } else if (imp.relative) {
                    imppath = cat(DirOf(path), imp.path, ".goose");
                } else {
                    // A file under this package's root; a module of a package the
                    // root declared (`import pkg;` is its entry, `import pkg.sub;`
                    // its sub.goose); a blessed name, its package loaded as if
                    // the root had declared it (§4.5); the standard library.
                    auto local = cat(ast.packages[pkg].root, imp.path, ".goose");
                    auto first = imp.path.substr(0, imp.path.find('/'));
                    auto rest = imp.path.size() > first.size() ? imp.path.substr(first.size() + 1)
                                                               : first;
                    auto it = declared.find(first);
                    // A package's own name, from inside it, is its own file.
                    if (it != declared.end() && it->second.pkg == pkg) it = declared.end();
                    if (it == declared.end() && failedpkgs.count(first)) continue;
                    auto blessed = it == declared.end() && !available(local) ? BlessedLookup(first)
                                                                               : nullptr;
                    if (blessed && failedpkgs.count(blessed->package)) continue;
                    if (blessed) pkgname = blessed->package;
                    if (it != declared.end()) {
                        if (available(local))
                            ImportError(filename, imp,
                                        cat(imp.path, " is both a file of this package (", local,
                                            ") and the declared package ", first, "'s module"));
                        imppkg = it->second.pkg;
                        imppath = cat(ast.packages[imppkg].root, rest, ".goose");
                    } else if (blessed) {
                        try {
                            imppkg = loadblessed(*blessed);
                        } catch (CompileError &e) {
                            ImportError(filename, imp, e.msg);
                        }
                        imppath = cat(ast.packages[imppkg].root, rest, ".goose");
                    } else {
                        imppath = local;
                        if (!available(local)) {
                            for (auto &dir : stdlibdirs) {
                                auto cand = cat(dir, imp.path, ".goose");
                                if (available(cand)) {
                                    imppath = cand;
                                    imppkg = stdlibpkg(dir);
                                    break;
                                }
                            }
                            // Not found: where it was looked for, the standard
                            // library being the directories that hold std.goose.
                            if (imppath == local) {
                                auto name = imp.path;
                                for (auto &c : name) if (c == '/') c = '.';
                                auto msg = cat("cannot find the module ", name,
                                               ", looked for\n    ",
                                               ForwardSlashes(AbsolutePath(local)));
                                auto havestd = false;
                                for (auto &dir : stdlibdirs)
                                    if (FileExists(cat(dir, "std.goose"))) {
                                        havestd = true;
                                        auto cand = cat(dir, imp.path, ".goose");
                                        Append(msg, "\n    ", ForwardSlashes(AbsolutePath(cand)));
                                    }
                                if (!havestd) {
                                    Append(msg, "\nand found no standard library, looking in");
                                    for (auto &dir : stdlibdirs)
                                        Append(msg, "\n    ", ForwardSlashes(AbsolutePath(dir)));
                                    Append(msg, "\nset --stdlib or GOOSE_STDLIB to its directory");
                                }
                                ImportError(filename, imp, msg);
                            }
                        }
                    }
                }
                auto [entry, first] = loaded.try_emplace(PathKey(imppath), imppath);
                importsof[fileidx].push_back(entry->second);
                ast.imports.push_back({ imp.line, imp.end, entry->second });
                if (first) {
                    queue.push_back({ imppath, imppkg });
                    importedat.emplace(imppath, make_pair(filename, imp));
                }
            } catch (CompileError &e) {
                if (e.diags.empty()) ast.Report(ImportDiagnostic(filename, imp, e.msg));
                for (auto &d : e.diags) ast.Report(d);
                if (!pkgname.empty() && !declared.count(pkgname)) failedpkgs.insert(pkgname);
            }
        }
    }
    // A namespace alias's target must be a namespace some file declares,
    // which only now are all known. Where an error came first, a file that
    // would have declared it may be the one that failed to load or parse,
    // so the target is not reported as well. An alias may take the name of
    // a namespace: it holds in its own file alone, which then reaches that
    // namespace only through an alias of another name.
    if (ast.errors.empty())
        for (auto &a : ast.nsaliases) {
            if (ast.FindNS(a.target)) continue;
            Diagnostic d;
            d.where = LocOf(a.targetline);
            d.where.endline = a.targetline.line;
            d.where.endcol = a.targetline.col + (int)a.target.size();
            d.message = cat("unknown namespace ", a.target, " in namespace alias ", a.name);
            ast.Report(d);
        }
    // Globals initialize in import order: everything a file imports runs before
    // the file's own, so a global initializer may name an imported global
    // (`let IDENT = Xf { ..., t: float3_0 }`). Files parse in worklist order,
    // which is not that, so rank them by a post-order walk of the import graph
    // and stable-sort the initialization list by rank. A file in an import
    // cycle is visited once, and its rank is then whatever the walk reached
    // first, which is all that order can mean there.
    vector<int> rank(ast.sources.size(), 0);
    vector<char> state(ast.sources.size(), 0);   // 0 unvisited, 1 on the stack, 2 ranked.
    auto next = 0;
    std::function<void(int)> visit = [&](int f) {
        if (state[f]) return;
        state[f] = 1;
        for (auto &p : importsof[f]) {
            auto it = fileof.find(p);
            if (it != fileof.end()) visit(it->second);
        }
        state[f] = 2;
        rank[f] = next++;
    };
    for (size_t i = 0; i < ast.sources.size(); i++) visit((int)i);
    std::stable_sort(ast.globals.begin(), ast.globals.end(),
                     [&](VarDecl *a, VarDecl *b) {
                         return rank[a->line.fileidx] < rank[b->line.fileidx];
                     });
    // A sidecar's dylibs entry names a library some extern block declares
    // (§7.10): the program's, one in its own files or any package it uses;
    // a package's, one of its own. A package's blocks are those of all its
    // files, including optional modules, even when its entry is checked
    // as the root file. Scan only for a name no parsed block has.
    vector<set<string>> scanned(ast.packages.size());
    vector<bool> isscanned(ast.packages.size());
    auto scannedlibs = [&](size_t p) -> const set<string> & {
        if (!isscanned[p]) {
            PackageExternNames(ast, (int)p, &scanned[p], p == 0);
            isscanned[p] = true;
        }
        return scanned[p];
    };
    for (size_t p = 0; p < ast.packages.size(); p++) {
        auto &pkg = ast.packages[p];
        for (auto &d : pkg.dylibs) {
            auto found = false;
            for (auto sf : ast.functions)
                if (sf->dylib == d.name && (p == 0 || ast.filepkg[sf->line.fileidx] == (int)p))
                    found = true;
            for (size_t q = 1; q < ast.packages.size() && !found; q++)
                if ((p == 0 || q == p) && !ast.packages[q].stdlib && ast.packages[q].builtin < 0 &&
                    !ast.packages[q].root.empty() && scannedlibs(q).count(d.name))
                    found = true;
            // An entry checked as the root has the same optional modules
            // as when its package is imported. This is validation only;
            // the program's native symbol table still uses parsed files.
            if (!found && p == 0 && scannedlibs(0).count(d.name))
                found = true;
            if (!found)
                throw CompileError { cat(pkg.sidecar, ": dylibs maps ", d.name, ", which no "
                                         "extern block ", p == 0 ? "in the program" : "of the package",
                                         " names") };
        }
    }
}

// Parses a program's dump as a program of its own and requires that dumping
// that gives back the same text: what `goose --dump` of the dump written to a
// file would print. `path` is where the dump's diagnostics say they are.
void CheckRoundtrip(const string &dumped, const string &path,
                    const vector<string> &stdlibdirs, const string &exedir) {
    Ast again;
    again.sink = [](const Diagnostic &) {};
    try {
        ParseProgram(again, path, stdlibdirs, exedir,
                     [&](const string &p) -> const string * { return p == path ? &dumped : nullptr; });
        if (!again.errors.empty()) throw CompileError { again.errors.front().text };
    } catch (CompileError &e) {
        throw CompileError { cat("the dump does not parse again:\n", e.msg) };
    }
    string redumped;
    again.Dump(redumped);
    if (redumped == dumped) return;
    // The first line that differs, which is where the two parses part.
    size_t pos = 0, line = 1;
    while (pos < dumped.size() && pos < redumped.size() && dumped[pos] == redumped[pos]) {
        if (dumped[pos] == '\n') line++;
        pos++;
    }
    auto lineat = [&](const string &s) {
        auto start = pos ? s.rfind('\n', pos - 1) : string::npos;
        start = start == string::npos ? 0 : start + 1;
        auto end = s.find('\n', pos);
        return s.substr(start, end == string::npos ? string::npos : end - start);
    };
    throw CompileError { cat("the dump does not roundtrip: its line ", line, " reads\n    ",
                             lineat(dumped), "\nand dumps again as\n    ", lineat(redumped)) };
}

// One word of a GCC-style dependency rule. Do not silently interpret a
// filename as a pattern, another rule, a recipe, or an order-only prerequisite.
static string DepWord(const string &path) {
    auto p = filesystem::path(path);
    auto name = p.generic_string();
    auto drive = p.root_name().generic_string();
    string s;
    for (size_t i = 0; i < name.size(); i++) {
        auto c = name[i];
        if (c == '$') s += '$';
        else if (c == ' ' || c == '#' || (c == ':' && i >= drive.size())) s += '\\';
        else if ((unsigned char)c < ' ' || strchr("\\*?[]%;|=", c))
            throw CompileError { cat("--depfile cannot represent this path: ", path) };
        s += c;
    }
    return s;
}

// New outputs need not exist yet. Resolve their existing prefix, and
// also use equivalent below to catch hard links between existing files.
static string FileKey(const string &path) {
    std::error_code ec;
    auto abs = filesystem::absolute(path, ec);
    auto resolved = filesystem::weakly_canonical(abs, ec);
    auto name = ec ? AbsolutePath(path) : resolved.generic_string();
    #ifdef _WIN32
        for (auto &c : name) c = (char)tolower((unsigned char)c);
    #endif
    return name;
}

static void CheckOutputs(const Ast &ast, const vector<string> &includes,
                         const vector<pair<string, string>> &outputs) {
    vector<string> prior;
    for (auto &[what, dest] : outputs) {
        if (dest.empty()) continue;
        auto key = FileKey(dest);
        auto exists = PathExists(dest);
        auto distinct = [&](const string &path) {
            if (path.empty()) return;
            std::error_code ec;
            if (FileKey(path) == key || (exists && filesystem::equivalent(path, dest, ec)))
                throw CompileError { cat(what, " would overwrite ", path) };
        };
        for (auto &path : prior) distinct(path);
        prior.push_back(dest);
        for (auto &source : ast.sources) distinct(source.first);
        if (ast.embeddedinputs) for (auto &path : *ast.embeddedinputs) distinct(path);
        for (auto &path : includes) distinct(path);
        for (auto &pkg : ast.packages) {
            if (pkg.hassidecar) distinct(pkg.sidecar);
            for (auto &path : pkg.csources) distinct(path);
            for (auto &path : pkg.cheaders) distinct(path);
        }
    }
}

// Only the sources the compiler read, never everything under a package
// directory. The C compiler tracks the headers included by the generated C.
static string DependencyRule(const Ast &ast, const string &output) {
    map<string, string> paths;
    auto add = [&](const string &path) { paths.emplace(FileKey(path), path); };
    for (auto &source : ast.sources) add(source.first);
    for (auto &pkg : ast.packages) if (pkg.hassidecar) add(pkg.sidecar);
    for (auto &path : *ast.embeddedinputs) add(path);
    auto rule = cat(DepWord(output), ":");
    for (auto &entry : paths) Append(rule, " ", DepWord(entry.second));
    rule += "\n";
    for (auto &entry : paths)
        if (entry.second != ast.sources[0].first)
            Append(rule, DepWord(entry.second), ":\n");
    return rule;
}

void DumpTokens(const string &path) {
    string contents;
    if (!LoadSource(path, contents)) throw CompileError { cat("cannot open file: ", path) };
    Lexer lex(path, contents);
    string s;
    while (lex.tok != T_EOF) {
        Append(s, TName(lex.tok));
        switch (lex.tok) {
            case T_IDENT:  Append(s, " ", lex.attr); break;
            case T_INTLIT: Append(s, " ", (uint64_t)lex.ival, " (", lex.attr, ")"); break;
            case T_FLTLIT: Append(s, " ", lex.fval); break;
            case T_STRLIT: s += " "; EscapeString(s, lex.sval, '"'); break;
            default: break;
        }
        s += "\n";
        lex.Next();
    }
    fputs(s.c_str(), stdout);
}

// The runtime C sources embedded into the compiler (runtime_inline.h), in the
// order a standalone program holds them (runtime.h has how they divide), and
// goose.h, the header native parts compile against (native.h).
static const char *runtimefiles[] = { "runtime.h", "runtime_impl.h", "runtime_threads.h",
                                      "runtime_ext.h", "runtime_os.h", "goose.h", "jit_c.h",
                                      "runtime_lanes.h" };

static string RuntimeSections(std::initializer_list<const char *> names) {
    string s;
    for (auto name : names)
        for (auto &rf : runtime_files)
            if (string_view(rf.name) == name)
                Append(s, "/* ==== ", rf.name, " ==== */\n", rf.text, "\n");
    return s;
}

// The lane layer's intrinsics (runtime_lanes.h) for a program whose C is
// `code`: the sections of the units its lowered loops have, each of which
// names GS_VW(<unit>) in its head, and the others cut, which spares the C
// compiler their definitions.
static string LanesFor(const string &code) {
    auto text = RuntimeSections({ "runtime_lanes.h" });
    string defs = "#define GS_LANES_UNITS 1\n";
    for (int u : { 8, 16, 32, 64 }) {
        if (code.find(cat("GS_VW(", u, ")")) != string::npos) {
            Append(defs, "#define GS_LANES_U", u, " 1\n");
            continue;
        }
        auto open = cat("#if GS_LANES_U", u, "\n"), close = cat("#endif /* GS_LANES_U", u, " */\n");
        for (size_t b; (b = text.find(open)) != string::npos;) {
            auto e = text.find(close, b);
            if (e == string::npos) break;
            text.erase(b, e + close.size() - b);
        }
    }
    return defs + text;
}

// What a separately built program and its runtime object must agree on: a
// hash of the runtime's text, which names the runtime's entry point.
string RuntimeVersion() {
    uint64_t h = 14695981039346656037ull;
    for (auto &rf : runtime_files) {
        string_view text = rf.text;
        for (size_t i = 0; i < text.size(); i += 8) {
            uint64_t word = 0;
            memcpy(&word, text.data() + i, min(text.size() - i, (size_t)8));
            h = (h ^ word) * 1099511628211ull;
            h ^= h >> 32;
        }
    }
    char buf[17];
    snprintf(buf, sizeof(buf), "%012llx", (unsigned long long)(h >> 16));
    return buf;
}

// The runtime object's C (goose --emit-runtime): the runtime that programs
// written with -o declare extern, for any program this compiler writes.
string RuntimeObjectSource() {
    return cat("/* The Goose runtime, written by `goose --emit-runtime`. Do not edit.\n"
               "   Compile it once, with the C compiler and flags of the programs it is\n"
               "   for, and link the object with every program `goose -o` writes (all\n"
               "   but --standalone ones). It needs no -D: a program hands the runtime\n"
               "   its configuration as it starts. A program from another version of\n"
               "   the compiler fails to link against it, missing gs_rt_start_<version>. */\n\n"
               "#define GS_SEPARATE_RUNTIME 1\n#define GS_RUNTIME_OBJECT 1\n"
               "#define GS_NEED_THREADS 1\n#define GS_RUNTIME_VERSION ", RuntimeVersion(),
               "\n\n", RuntimeSections({ "runtime.h", "runtime_impl.h", "runtime_threads.h",
                                          "runtime_ext.h", "runtime_os.h" }));
}

// Locates the src/runtime/ directory (only needed by --gen-runtime-header):
// an explicit env override, next to the executable, or relative to it in the
// source tree layout.
string FindRuntimeDir(const char *exe) {
    vector<string> cands;
    if (auto env = getenv("GOOSE_RUNTIME")) cands.push_back(cat(env, "/"));
    auto exedir = DirOf(exe);
    cands.push_back(cat(exedir, "runtime/"));
    cands.push_back(cat(exedir, "../../src/runtime/"));
    cands.push_back(cat(exedir, "../src/runtime/"));
    cands.push_back("src/runtime/");
    for (auto &dir : cands) {
        string probe;
        if (LoadFile(cat(dir, runtimefiles[0]), probe)) return dir;
    }
    throw CompileError { "cannot locate the runtime sources (src/runtime); "
                         "set GOOSE_RUNTIME" };
}

// Regenerates src/runtime_inline.h from src/runtime/, so the compiler binary
// is self-contained. Anyone editing the runtime re-runs this and rebuilds.
void GenRuntimeHeader(const char *exe) {
    auto dir = FindRuntimeDir(exe);
    string out = "// Generated by `goose --gen-runtime-header` from src/runtime/. "
                 "Do not edit.\n#pragma once\n\nnamespace goose {\n\n"
                 "struct RuntimeFile {\n    const char *name;\n    string_view text;\n"
                 "};\n\ninline const RuntimeFile runtime_files[] = {\n";
    for (auto rf : runtimefiles) {
        string src;
        if (!LoadFile(cat(dir, rf), src))
            throw CompileError { cat("cannot read runtime file: ", dir, rf) };
        if (src.find(")GSRT\"") != string::npos)
            throw CompileError { cat(rf, " contains the raw-string delimiter )GSRT\"") };
        Append(out, "    { \"", rf, "\", string_view(\n");
        // Blank-line boundaries keep chunks stable when earlier text changes.
        // Older MSVC caps single literals at ~16K, so long paragraphs also split.
        size_t pos = 0;
        while (pos < src.size()) {
            auto end = std::min(pos + 8000, src.size());
            for (auto line = pos; line < end;) {
                auto nl = src.find('\n', line);
                if (nl == string::npos || nl >= end) break;
                if (src.find_first_not_of(" \t\r", line) >= nl) {
                    end = nl + 1;
                    break;
                }
                line = nl + 1;
            }
            if (end < src.size() && src[end - 1] != '\n') {
                auto nl = src.rfind('\n', end - 1);
                if (nl != string::npos && nl >= pos) end = nl + 1;
            }
            Append(out, "R\"GSRT(", string_view(src).substr(pos, end - pos), ")GSRT\"\n");
            pos = end;
        }
        if (src.empty()) out += "\"\"\n";
        out += "    ) },\n";
    }
    out += "};\n\n}  // namespace goose\n";
    auto path = cat(dir, "../runtime_inline.h");
    if (!WriteFileChecked(path, out)) throw CompileError { cat("cannot write ", path) };
    printf("wrote %s (%d bytes)\n", path.c_str(), (int)out.size());
}

// At the end of this file, past the system headers it needs.
int RunOnCompilerStack(const function<int()> &fn);

// What --multi-test prints on a line of its own on stdout and on stderr after
// each file, with the exit code a run on the file alone would have had and
// the file's name as given.
constexpr const char *MULTIMARK = "==== goose --multi-test: exit";

// The options run, build and check share, for their help.
constexpr const char *COMPILEOPTIONS =
R"(  --stats               Print what the compile did: the declarations parsed,
                        the specializations, the optimizations, the bounds
                        checks removed and the files written.
  --color when          Color errors and warnings: auto (on a terminal, unless
                        NO_COLOR is set), always or never.
  --diagnostics json    Print the errors and warnings as JSON on stdout, and
                        the --stats lines on stderr.
  --offline             Fetch nothing: a package that is not fetched is an
                        error at its import, which goose fetch resolves.
  -D NAME[=VALUE]       Define a C macro in the generated program (or -DNAME).
  --stdlib dir          The standard library's directory (or GOOSE_STDLIB);
                        found from where goose is by default.
  --update              Fetch packages at a tag or branch again (a commit is
                        never fetched again).
  --stack-reserve size  Address space reserved per data stack, from 64K, with a
                        K, M, G or T suffix (default 2G).
  --stacks              Report the data stacks the program and each worker can
                        take, and the cap that puts on hardware_threads().
  --no-bce              Keep every bounds check.
  --bce-lines           Report bounds checks and loop independence by line.
  --simd level[+]       The instruction set a build's simd for loops and simd
                        fns are compiled for: sse2, avx2, avx512 or native
                        (this machine's). With a + after it, that set and the
                        ones above it, picked at run time (default sse2+).
  --claims              Report what is known of each function of the program:
                        the checks proven and those kept, and why, what may
                        abort, its effects, and which loops have independent
                        iterations.
  --claims-json         The same as JSON.
  --claims-since file   Compare with an earlier report of --claims-json: what
                        was proven then and is not now, and what a function
                        may do now that it could not.
  --simd-report         Report how each simd for was lowered to lanes, or why not.
  --specs               Print the specializations of each function.
)";

constexpr const char *DEBUGOPTION =
R"(  --debug               Overflow, range and tag checks that name the source
                        line they fail on.
  -g, --debug-info      --debug, and the C built for a debugger: #line
                        directives, a debug map, -O0 unless an -O is given,
                        and under goose run the Goose frames of a failure.
)";

// The help on a command or topic, `goose help` or `goose --help`'s for ""
// or "help", and "" for none. Each starts with its usage lines and a blank
// line, which a command line without a file prints.
string HelpText(const string &topic) {
    if (topic.empty() || topic == "help") return
R"(usage: goose <command> file.goose [options]
       goose file.goose [options] [-- program args...]

Commands:
  run        Compile a program and run it in this process, which goose
             file.goose does too.
  build      Build an executable or shared library with a C compiler.
  check      Parse and typecheck a program, and run nothing.
  doc        List a file's signatures or look up a declaration by name.
  fetch      Fetch the packages a program declares.
  format     Rewrite Goose files in the standard layout.
  toolchain  Report the C compiler, cmake and git found, and GOOSE_HOME.
  version    Print the compiler's version (or --version).
  lsp        Serve an editor over the Language Server Protocol.
  completion Print a shell's completion script for goose.
  help       Print this (or --help, -h); with a command, that command's help.

Common options:
  -O0, -O1, -O2   Inlining level (default -O2; -O0 with -g).
  --debug         Overflow, range and tag checks that name the source line
                  they fail on.
  -g, --debug-info
                  --debug, and the program built for a debugger.
  --stats         Print what the compile did (declarations, bounds checks
                  removed, files written).
  --color when    Color errors and warnings: auto (on a terminal, unless
                  NO_COLOR is set), always or never.
  -- args...      What follows is the program's arguments.

Environment:
  GOOSE_HOME      Fetched packages, build intermediates and settings
                  (default ~/.goose).
  GOOSE_CC        The C compiler, where --cc is not given.
  GOOSE_STDLIB    The standard library, where --stdlib is not given.
  GOOSE_PROGRESS  plain or live: how progress shows on stderr.

goose <command> --help, or goose help <command>, lists a command's options.
goose help c covers writing the C yourself (goose -o out.c), and goose help
internals the options for looking into the compiler and testing it. goose
help --man prints all of the help as a man page.
)";
    if (topic == "run") return cat(
R"(usage: goose run file.goose [options] [-- program args...]
       goose file.goose [options] [-- program args...]

Compiles the program and runs it in this process with TinyCC, and exits with
its exit code. What follows -- is the program's arguments. A program that
starts threads needs goose build.

Options:
  -O0, -O1, -O2         Inlining level (default -O2; -O0 with -g).
)", DEBUGOPTION, COMPILEOPTIONS,
R"(  --cc name|path        The C compiler for packages' native parts: msvc,
                        clang-cl, clang, gcc, ftlc, cc or a path (or GOOSE_CC).
  -v                    Print each command that builds a native part, and
                        what it prints.
)");
    if (topic == "build") return cat(
R"(usage: goose build file.goose [options]

Builds an executable beside the source with a C compiler on this machine,
or a shared library with --shared (goose toolchain says which), linking the
runtime and the native parts of the packages the program uses. Intermediates
go under GOOSE_HOME.

Options:
  -o exe                Where the executable goes.
  -O0, -O1, -O2         Inlining level (default -O2; -O0 with -g). The C
                        compiler optimizes at every level, unless --debug.
  --debug               Overflow, range and tag checks that name the source
                        line they fail on, and C debug information.
  -g, --debug-info      --debug, and the C built for stepping the Goose source
                        in a debugger: #line directives, no inlining unless an
                        -O is given, and a debug map beside the C.
)", COMPILEOPTIONS,
R"(  --cc name|path        The C compiler: msvc, clang-cl, clang, gcc, ftlc, cc or
                        a path (or GOOSE_CC; by default the first one found).
  --standalone          Compile the runtime into the program rather than link
                        the runtime object built once per C compiler.
  --split N             Compile generated C as up to N parallel units before
                        linking (1 to 32; no --standalone, --shared or C headers).
  --shared              Build a self-contained shared library (.dll, .dylib or
                        .so). Its export fns and goose_init/goose_exit are the
                        host entry points; implies --standalone.
  --header out.h        With --shared: also write the host's header, declaring
                        the export fns and goose_init/goose_exit.
  -v                    Print each command the build runs and what it prints.
  --dry-run             Print the build commands without fetching packages,
                        writing build outputs or running the commands.
)");
    if (topic == "check") return cat(
R"(usage: goose check file.goose [options]

Parses and typechecks the program and what it imports, and writes and runs
nothing.

Options:
)", COMPILEOPTIONS);
    if (topic == "doc") return
R"(usage: goose doc file.goose|module [qualified-name] [options]

Lists the declarations in the file or module, in source order. A module
name is resolved as an import. With a name, prints each match in that
module and its imports, with its source location, documentation and members.
Use a qualified name, or a short name with a module. Parses only: needs no
main, fetches nothing and runs nothing.

Options:
  --stdlib dir          The standard library's directory (or GOOSE_STDLIB).
  --offline             Already the default for doc.
  --color when          Color diagnostics: auto, always or never.
)";
    if (topic == "fetch") return
R"(usage: goose fetch [--update] file.goose

Fetches the packages the program declares from git into GOOSE_HOME, and
compiles nothing. A run or a build fetches what is missing as well.

Options:
  --update              Fetch packages at a tag or branch again (a commit is
                        never fetched again).
)";
    if (topic == "format") return
R"(usage: goose format [--check] file.goose|dir...
       goose format [-]

Rewrites each file in the standard layout, in place: indentation, the
spaces between tokens, blank lines and trailing commas, with the types
and =s of a run of declarations lined up in columns. Line breaks stay
where they are. A directory stands for the .goose files under it, less
those in directories whose names start with a dot and in build trees. With
no files, or -, it formats standard input to standard output. A file that
does not parse is left as it is, with its errors.

Options:
  --check               Write nothing: list the files that are not formatted.

Exit status:
  0                     Every file is formatted (or now is).
  1                     --check found a file that is not.
  2                     A file does not parse or cannot be read or written,
                        or an option is wrong.
)";
    if (topic == "lsp") return
R"(usage: goose lsp [--stdio] [--stdlib dir]
       goose lsp --probe

Serves an editor over the Language Server Protocol, on stdin and stdout:
diagnostics as files change, hover, go to definition, references and
rename, document and workspace symbols, semantic highlighting, signature
help, completion, inlay hints, folding and selection ranges, code
lenses, and formatting as goose format does. It analyzes the programs whose entry files the editor configures
(the initializationOptions' entryFiles, with the standard library's
directory as stdlib) and every open file none of them imports; the
initializationOptions' commands are the client's own commands a code lens
may name (goose.run, goose.showInstantiations). It fetches nothing: a
package not fetched is an error at its import, which goose fetch resolves.

Options:
  --probe               Print the protocol version and exit.
  --stdio               Serve on stdin and stdout, as it does anyway.
  --stdlib dir          The standard library's directory (or GOOSE_STDLIB).
)";
    if (topic == "toolchain") return
R"(usage: goose toolchain [--cc name|path] [--json] [--refresh]

Reports the C compiler a build would use, cmake, git, GOOSE_HOME and the
modules compiled into goose. Exits with 1 when there is no C compiler.

Options:
  --cc name|path        Look for this C compiler: msvc, clang-cl, clang, gcc,
                        ftlc, cc or a path (or GOOSE_CC).
  --json                Report as JSON.
  --refresh             Set up Visual Studio's environment again rather than
                        take the one kept from last time.
)";
    if (topic == "version") return
R"(usage: goose version
       goose --version

Prints the compiler's version and the runtime's: a hash of the runtime's
text, which the runtime that goose --emit-runtime writes has to match.
)";
    if (topic == "completion") return
R"(usage: goose completion bash|zsh|fish|powershell

Prints the script that completes goose's commands, options and .goose
files in that shell. To have it in every shell:

  bash        goose completion bash > ~/.local/share/bash-completion/completions/goose
  zsh         goose completion zsh > "${fpath[1]}/_goose"
  fish        goose completion fish > ~/.config/fish/completions/goose.fish
  powershell  goose completion powershell >> $PROFILE

or, for the shell at hand, source <(goose completion bash) (or zsh).
)";
    if (topic == "c") return cat(
R"(usage: goose -o out.c file.goose [options]
       goose --emit-runtime runtime.c
       goose --<package>-link msvc|cc

Writes the program's C, for a build of your own or a C host. It links with
the runtime that --emit-runtime writes, compiled once with the C compiler
and flags the programs use. goose build --dry-run prints the commands for
the program at hand.

Options:
  -o out.c              Write the program's C rather than run it.
  --standalone          Write C that holds the whole runtime and builds alone.
  --header out.h        Also write a header for a C host, which supplies main,
                        starts the program through goose_init and may end it
                        through goose_exit.
  --include header.h    Have the C include this header (may be repeated).
  --depfile out.d       Write the C file's dependencies for Make or Ninja.
  --jit                 Also run the program in this process.
  --emit-runtime out.c  Write the runtime's C.
  --<package>-link msvc|cc
                        Print the response file that links the native part of
                        a package compiled into goose (--gfx-link cc).
  -O0, -O1, -O2         Inlining level (default -O2; -O0 with -g).
)", DEBUGOPTION, COMPILEOPTIONS);
    if (topic == "internals") return cat(
R"(usage: goose [options] file.goose

Options for looking into what the compiler does, and for its test suite.

Options:
  --tokens              Print the file's tokens.
  --parse               Stop after parsing.
  --check               Stop after typechecking, as goose check does.
  --dump                Print the parsed program back as source.
  --dump-docs           Print the documentation comments of the program's
                        declarations, fields and variants.
  --dump-file out       Write that dump to a file, and go on.
  --roundtrip           Check that the dump parses and dumps back to itself.
  --multi-test file...  Compile each file as a run of its own would, ending what
                        each printed with a line on stdout and on stderr:
                        `)", MULTIMARK, R"( <code> <file>`.
                        A % in -o stands for each file's name.
  --bce-test            Verify the `// bce:elide` and `// bce:keep` annotations.
  --unsafe-no-rf-check  Leave out the checks after calls that a `return ...
                        from` can pass through: unsound, for pricing them only.
  --reverse-independent
                        Reverse independent count, range and fixed-size element
                        loops to compare successful runs. The first failing
                        iteration can change when a program aborts.
  --no-copy-elision     Copy every argument and result of a fixed struct over
                        256 bytes, which the C otherwise often shares: a
                        reference the same program must print the same with.
  --gen-runtime-header  Regenerate src/runtime_inline.h from src/runtime/.

goose format --verify file.goose|dir... formats each file in memory and
writes nothing: it checks the result as a format does, and that formatting
it again changes nothing, and skips a file that does not parse.
)");
    return "";
}

// The diagnostics as `--diagnostics json` prints them: an array with one
// object per error or warning, holding its severity, its message, where it
// is (the file as the compiler names it, its 1-based line and byte column,
// and one past its last byte as endLine and endCol, each left out where
// unknown), the related lines after the message the same way, and the text
// the terminal would have shown.
string DiagnosticsJson(const vector<Diagnostic> &diags, const Ast *ast) {
    string s = "[";
    auto where = [&](const DiagLoc &w) {
        if (!ast || w.fileidx < 0 || w.fileidx >= (int)ast->sources.size()) return;
        s += ", \"file\": ";
        JsonQuote(s, ast->sources[w.fileidx].first);
        Append(s, ", \"line\": ", w.line);
        if (w.col > 0) Append(s, ", \"col\": ", w.col);
        if (w.endline > 0) Append(s, ", \"endLine\": ", w.endline, ", \"endCol\": ", w.endcol);
    };
    for (size_t i = 0; i < diags.size(); i++) {
        auto &d = diags[i];
        Append(s, i ? ",\n  {" : "\n  {", "\"severity\": \"", d.warning ? "warning" : "error",
               "\", \"message\": ");
        JsonQuote(s, d.message);
        where(d.where);
        if (!d.related.empty()) {
            s += ", \"related\": [";
            for (size_t j = 0; j < d.related.size(); j++) {
                Append(s, j ? ", {" : "{", "\"message\": ");
                JsonQuote(s, d.related[j].message);
                where(d.related[j].where);
                s += "}";
            }
            s += "]";
        }
        s += ", \"text\": ";
        JsonQuote(s, d.text);
        s += "}";
    }
    s += diags.empty() ? "]\n" : "\n]\n";
    return s;
}

// A size with an optional K, M, G or T suffix (--stack-reserve).
bool ParseSize(string s, uint64_t &out) {
    if (!s.empty() && toupper((unsigned char)s.back()) == 'B') s.pop_back();
    if (s.empty()) return false;
    uint64_t mult = 1;
    switch (toupper((unsigned char)s.back())) {
        case 'K': mult = 1ull << 10; s.pop_back(); break;
        case 'M': mult = 1ull << 20; s.pop_back(); break;
        case 'G': mult = 1ull << 30; s.pop_back(); break;
        case 'T': mult = 1ull << 40; s.pop_back(); break;
    }
    if (s.empty() || s.size() > 18 || s.find_first_not_of("0123456789") != string::npos)
        return false;
    auto n = strtoull(s.c_str(), nullptr, 10);
    if (n > UINT64_MAX / mult) return false;
    out = n * mult;
    return true;
}

// The value of a runtime configuration macro as runtime.h spells its
// defaults and a -D may: an integer with C suffixes, or `(N << M)`.
bool ParseConfigValue(string s, uint64_t &out) {
    auto strip = [](string &t) {
        while (!t.empty() && isspace((unsigned char)t.back())) t.pop_back();
        size_t i = 0;
        while (i < t.size() && isspace((unsigned char)t[i])) i++;
        t.erase(0, i);
    };
    strip(s);
    while (s.size() >= 2 && s.front() == '(' && s.back() == ')') {
        s = s.substr(1, s.size() - 2);
        strip(s);
    }
    auto num = [&](string t, uint64_t &v) {
        strip(t);
        while (!t.empty() && (tolower((unsigned char)t.back()) == 'u' ||
                              tolower((unsigned char)t.back()) == 'l'))
            t.pop_back();
        if (t.empty() || t.size() > 19 || t.find_first_not_of("0123456789") != string::npos)
            return false;
        v = strtoull(t.c_str(), nullptr, 10);
        return true;
    };
    if (auto sh = s.find("<<"); sh != string::npos) {
        uint64_t a, b;
        if (!num(s.substr(0, sh), a) || !num(s.substr(sh + 2), b) || b > 63) return false;
        out = a << b;
        return true;
    }
    return num(s, out);
}

// The data stack configuration the generated program compiles with, for
// the --stacks report: the runtime's defaults (runtime.h), then the -D
// given, --stack-reserve's among them. A -D the compiler cannot read keeps
// the default in the report; the C compiler sees it either way.
CodeGen::StackConfig StackConfigOf(const vector<string> &cdefines) {
    string_view runtime;
    for (auto &rf : runtime_files)
        if (string_view(rf.name) == "runtime.h") runtime = rf.text;
    auto value = [&](const char *name, uint64_t &out) {
        auto key = cat("#define ", name, " ");
        if (auto at = runtime.find(key); at != string_view::npos) {
            auto line = runtime.substr(at + key.size());
            line = line.substr(0, line.find('\n'));
            if (auto c = line.find("/*"); c != string_view::npos) line = line.substr(0, c);
            ParseConfigValue(string(line), out);
        }
        for (auto &d : cdefines) {
            auto eq = d.find('=');
            if (d.substr(0, eq) == name)
                ParseConfigValue(eq == string::npos ? string("1") : d.substr(eq + 1), out);
        }
    };
    CodeGen::StackConfig cfg { 0, 0, 0, 0 };
    uint64_t maxstacks = 0;
    value("GS_STACK_RESERVE", cfg.reserve);
    value("GS_STACK_GAP", cfg.gap);
    value("GS_STACK_BUDGET", cfg.budget);
    value("GS_MAX_STACKS", maxstacks);
    cfg.maxstacks = (int64_t)maxstacks;
    return cfg;
}

// The commands, in the order the help lists them.
static const char *const VERBS[] = { "run", "build", "check", "doc", "fetch", "format", "toolchain",
                                     "version", "lsp", "completion", "help" };

// The edit distance between two words, for the command a mistyped one meant.
static size_t EditDistance(string_view a, string_view b) {
    vector<size_t> row(b.size() + 1);
    for (size_t j = 0; j <= b.size(); j++) row[j] = j;
    for (size_t i = 1; i <= a.size(); i++) {
        auto diag = row[0];
        row[0] = i;
        for (size_t j = 1; j <= b.size(); j++) {
            auto up = row[j];
            row[j] = min({ row[j] + 1, row[j - 1] + 1, diag + (a[i - 1] != b[j - 1]) });
            diag = up;
        }
    }
    return row[b.size()];
}

// The options a command's help names, for the completion scripts: the
// first word of each spelling on the lines that start with an option.
static vector<string> HelpOptions(const string &topic) {
    vector<string> opts;
    auto text = HelpText(topic);
    for (size_t pos = 0; pos < text.size();) {
        auto e = text.find('\n', pos);
        if (e == string::npos) e = text.size();
        auto line = string_view(text).substr(pos, e - pos);
        pos = e + 1;
        if (line.substr(0, 3) != "  -") continue;
        auto head = line.substr(2, line.find("  ", 2) - 2);
        for (size_t p = 0; p < head.size();) {
            auto comma = head.find(", ", p);
            auto spelling = head.substr(p, comma == string_view::npos ? string_view::npos : comma - p);
            auto word = string(spelling.substr(0, spelling.find(' ')));
            if (word != "--" && word.size() > 1 && find(opts.begin(), opts.end(), word) == opts.end())
                opts.push_back(word);
            if (comma == string_view::npos) break;
            p = comma + 2;
        }
    }
    return opts;
}

// What `goose completion <shell>` prints: completion of the commands, each
// command's options as its help names them, the help's topics, and .goose
// files and directories. "" for a shell it does not know.
static string CompletionScript(const string &shell) {
    vector<string> verbs(begin(VERBS), end(VERBS));
    vector<string> topics = verbs;
    topics.push_back("c");
    topics.push_back("internals");
    const vector<string> shells = { "bash", "zsh", "fish", "powershell" };
    // Each command's one-line summary, from the overview.
    map<string, string> summary;
    auto overview = HelpText("");
    for (auto &v : verbs) {
        auto at = overview.find(cat("\n  ", v, " "));
        if (at == string::npos) continue;
        auto start = overview.find_first_not_of(' ', at + 3 + v.size());
        auto end = overview.find('\n', start);
        summary[v] = overview.substr(start, end - start);
        // The lines it wraps onto, indented under it.
        while (overview.compare(end, 6, "\n     ") == 0) {
            auto next = overview.find_first_not_of(' ', end + 1);
            end = overview.find('\n', next);
            Append(summary[v], " ", overview.substr(next, end - next));
        }
    }
    // The options of the commands that take some; a file alone is a run.
    vector<pair<string, vector<string>>> optsof;
    for (auto &v : verbs)
        if (v != "help" && v != "completion" && v != "version") optsof.push_back({ v, HelpOptions(v) });
    auto words = [](const vector<string> &ws) {
        string s;
        for (auto &w : ws) Append(s, s.empty() ? "" : " ", w);
        return s;
    };
    auto runopts = words(HelpOptions("run"));
    string s;
    if (shell == "bash") {
        Append(s, "# goose completion bash: source this, or install it as\n"
                  "# ~/.local/share/bash-completion/completions/goose\n"
                  "_goose() {\n"
                  "    local cur=${COMP_WORDS[COMP_CWORD]} verb= i opts path\n"
                  "    for ((i = 1; i < COMP_CWORD; i++)); do\n"
                  "        case ${COMP_WORDS[i]} in -*) ;; *) verb=${COMP_WORDS[i]}; break ;; esac\n"
                  "    done\n"
                  "    case $verb in\n");
        for (auto &[v, opts] : optsof) Append(s, "        ", v, ") opts=\"", words(opts), "\" ;;\n");
        Append(s, "        help) COMPREPLY=($(compgen -W \"", words(topics), "\" -- \"$cur\")); return ;;\n"
                  "        completion) COMPREPLY=($(compgen -W \"", words(shells), "\" -- \"$cur\")); return ;;\n"
                  "        version) return ;;\n"
                  "        *) opts=\"", runopts, " --help --version\" ;;\n"
                  "    esac\n"
                  "    if [[ $cur == -* ]]; then COMPREPLY=($(compgen -W \"$opts\" -- \"$cur\")); return; fi\n"
                  "    COMPREPLY=()\n"
                  "    [[ -z $verb ]] && COMPREPLY=($(compgen -W \"", words(verbs), "\" -- \"$cur\"))\n"
                  "    while IFS= read -r path; do COMPREPLY+=(\"$path\"); done < <(\n"
                  "        compgen -f -X '!*.goose' -- \"$cur\"; compgen -d -- \"$cur\"\n"
                  "    )\n"
                  "}\n"
                  "complete -o filenames -F _goose goose\n");
    } else if (shell == "zsh") {
        Append(s, "#compdef goose\n"
                  "# goose completion zsh: source this, or install it as _goose in a\n"
                  "# directory on $fpath\n"
                  "_goose() {\n"
                  "    local verb word\n"
                  "    for word in ${words[2,CURRENT-1]}; do\n"
                  "        [[ $word == -* ]] || { verb=$word; break }\n"
                  "    done\n"
                  "    local -a opts\n"
                  "    case $verb in\n");
        for (auto &[v, opts] : optsof) Append(s, "        ", v, ") opts=(", words(opts), ") ;;\n");
        Append(s, "        help) compadd -- ", words(topics), "; return ;;\n"
                  "        completion) compadd -- ", words(shells), "; return ;;\n"
                  "        version) return ;;\n"
                  "        *) opts=(", runopts, " --help --version) ;;\n"
                  "    esac\n"
                  "    if [[ $PREFIX == -* ]]; then compadd -- $opts; return; fi\n"
                  "    if [[ -z $verb ]]; then\n"
                  "        local -a commands\n"
                  "        commands=(\n");
        for (auto &v : verbs) {
            string d;
            for (auto c : summary[v]) { if (c == '\'') d += "'\\''"; else if (c == ':') d += "\\:"; else d += c; }
            Append(s, "            '", v, ":", d, "'\n");
        }
        Append(s, "        )\n"
                  "        _describe command commands\n"
                  "    fi\n"
                  "    _files -g '*.goose'\n"
                  "}\n"
                  "if [[ $zsh_eval_context[-1] == loadautofunc ]]; then _goose \"$@\"; else compdef _goose goose; fi\n");
    } else if (shell == "fish") {
        auto quote = [](const string &t) {
            string q = "'";
            for (auto c : t) { if (c == '\'' || c == '\\') q += '\\'; q += c; }
            return q + "'";
        };
        Append(s, "# goose completion fish: install it as ~/.config/fish/completions/goose.fish\n"
                  "complete -c goose -f\n");
        for (auto &v : verbs)
            Append(s, "complete -c goose -n __fish_use_subcommand -a ", v, " -d ", quote(summary[v]), "\n");
        auto flag = [&](const string &cond, const string &o) {
            Append(s, "complete -c goose -n ", quote(cond), " ");
            if (o.rfind("--", 0) == 0) Append(s, "-l ", o.substr(2));
            else if (o.size() == 2) Append(s, "-s ", o.substr(1));
            else Append(s, "-o ", o.substr(1));
            s += "\n";
        };
        for (auto &[v, opts] : optsof)
            for (auto &o : opts) flag(cat("__fish_seen_subcommand_from ", v), o);
        string verbset;
        for (auto &v : verbs) Append(verbset, " ", v);
        for (auto &o : HelpOptions("run")) flag(cat("not __fish_seen_subcommand_from", verbset), o);
        Append(s, "complete -c goose -n '__fish_seen_subcommand_from help' -a ", quote(words(topics)), "\n"
                  "complete -c goose -n '__fish_seen_subcommand_from completion' -a ", quote(words(shells)), "\n"
                  "complete -c goose -n 'not __fish_seen_subcommand_from help completion version toolchain lsp' "
                  "-a '(__fish_complete_suffix .goose)'\n");
    } else if (shell == "powershell") {
        auto list = [](const vector<string> &ws) {
            string l = "@(";
            for (size_t i = 0; i < ws.size(); i++) Append(l, i ? ", " : "", "'", ws[i], "'");
            return l + ")";
        };
        Append(s, "# goose completion powershell: add this to $PROFILE\n"
                  "Register-ArgumentCompleter -Native -CommandName goose, goose.exe -ScriptBlock {\n"
                  "    param($wordToComplete, $commandAst, $cursorPosition)\n"
                  "    $words = @($commandAst.CommandElements | Select-Object -Skip 1 | ForEach-Object { $_.ToString() })\n"
                  "    if ($wordToComplete -and $words.Count -gt 0) { $words = @($words | Select-Object -First ($words.Count - 1)) }\n"
                  "    $verb = $words | Where-Object { $_ -notlike '-*' } | Select-Object -First 1\n"
                  "    $opts = switch ($verb) {\n");
        for (auto &[v, opts] : optsof) Append(s, "        '", v, "' { ", list(opts), " }\n");
        auto runlist = HelpOptions("run");
        runlist.push_back("--help");
        runlist.push_back("--version");
        Append(s, "        default { ", list(runlist), " }\n"
                  "    }\n"
                  "    $candidates = if ($verb -eq 'help') { ", list(topics), " }\n"
                  "        elseif ($verb -eq 'completion') { ", list(shells), " }\n"
                  "        elseif ($verb -eq 'version') { @() }\n"
                  "        elseif ($wordToComplete -like '-*') { $opts }\n"
                  "        else {\n"
                  "            $dir = Split-Path $wordToComplete\n"
                  "            $files = @(Get-ChildItem -Path \"$wordToComplete*\" -ErrorAction SilentlyContinue |\n"
                  "                Where-Object { $_.PSIsContainer -or $_.Extension -eq '.goose' } |\n"
                  "                ForEach-Object { if ($dir) { Join-Path $dir $_.Name } else { $_.Name } })\n"
                  "            if ($verb) { $files } else { ", list(verbs), " + $files }\n"
                  "        }\n"
                  "    $candidates | Where-Object { $_ -like \"$wordToComplete*\" } | ForEach-Object {\n"
                  "        [System.Management.Automation.CompletionResult]::new($_, $_, 'ParameterValue', $_)\n"
                  "    }\n"
                  "}\n");
    }
    return s;
}

// What `goose help --man` prints: the help of every command and topic as a
// man page, each kept as the terminal shows it.
static string ManPage() {
    auto roff = [](const string &text) {
        string s = ".nf\n";
        for (size_t pos = 0; pos < text.size();) {
            auto e = text.find('\n', pos);
            if (e == string::npos) e = text.size();
            auto line = string_view(text).substr(pos, e - pos);
            pos = e + 1;
            if (!line.empty() && (line[0] == '.' || line[0] == '\'')) s += "\\&";
            for (size_t i = 0; i < line.size(); i++) {
                auto c = line[i];
                if (c == '\\') s += "\\e";
                else if (c == '-') s += "\\-";
                else s += c;
                // troff takes `.`, `!` or `?` (past any closing `)]"'*`) followed by
                // spaces mid-line as the end of a sentence, and groff 1.25's -w style
                // warns about it, e.g. at "args...  What". `\&` keeps it a plain
                // character and prints nothing.
                if (c == '.' || c == '!' || c == '?') {
                    auto j = line.find_first_not_of(")]\"'*", i + 1);
                    if (j != string_view::npos && line[j] == ' ') s += "\\&";
                }
            }
            s += '\n';
        }
        return s + ".fi\n";
    };
    auto overview = HelpText("");
    auto body = overview.substr(overview.find("\n\n") + 2);
    string s;
    Append(s, ".TH GOOSE 1 \"\" \"goose ", CompilerVersion(), "\" \"Goose Manual\"\n"
              ".SH NAME\n"
              "goose \\- the Goose compiler, its build tool and its language server\n"
              ".SH SYNOPSIS\n", roff(overview.substr(0, overview.find("\n\n"))),
              ".SH DESCRIPTION\n", roff(body), ".SH COMMANDS\n");
    for (auto v : VERBS) {
        if (string_view(v) == "help") continue;
        Append(s, ".SS ", v, "\n", roff(HelpText(v)));
    }
    Append(s, ".SH WRITING THE C\n", roff(HelpText("c")),
              ".SH INTERNALS\n", roff(HelpText("internals")));
    return s;
}

// The index is just the requested file (source zero). A lookup also sees
// imports: the file that uses a package need not know where it is installed.
// Use the same parsed signatures and comments as editor hovers, before any
// name resolution, specialization or type inference.
static string DescribeApi(Ast &ast, string_view name, int indexfile = 0,
                          bool shortname = false) {
    string s;
    auto comment = [&](string_view doc, int indent) {
        auto text = DocText(doc);
        for (size_t pos = 0; pos < text.size();) {
            auto end = text.find('\n', pos);
            if (end == string::npos) end = text.size();
            Append(s, string(indent, ' '), string_view(text).substr(pos, end - pos), "\n");
            pos = end + 1;
        }
    };
    auto fields = [&](const vector<Field> &fs, int indent) {
        for (auto &f : fs) {
            if (f.ispad || f.hidden) continue;
            Append(s, string(indent, ' '), f.isconst ? "let " : "", f.name, ": ",
                   TypeText(f.type), f.defaultval ? " = ..." : "", "\n");
            comment(f.doc, indent + 4);
        }
    };
    for (auto d : ast.topdecls) {
        auto line = d->line;
        if (name.empty() && line.fileidx != indexfile) continue;
        auto matches = [&](string_view qname) {
            if (name.empty() || qname == name) return true;
            auto sep = qname.rfind("::");
            return shortname && name.find("::") == string_view::npos &&
                   qname.substr(sep == string_view::npos ? 0 : sep + 2) == name;
        };
        auto show = [&](const string &header, string_view doc) {
            if (!name.empty()) {
                if (!s.empty()) s += "\n";
                Append(s, ast.sources[line.fileidx].first, ":", line.line, "\n");
            }
            Append(s, header, "\n");
            if (!name.empty()) comment(doc, 4);
        };
        if (auto fd = Is<FnDecl>(d)) {
            auto sf = fd->sf;
            if (matches(sf->qname)) show(FnHeader(sf), sf->doc);
        } else if (auto sd = Is<StructDecl>(d)) {
            auto st = sd->st;
            if (!matches(st->qname)) continue;
            show(DeclDetail(st), st->doc);
            if (!name.empty()) fields(st->fields, 4);
        } else if (auto ed = Is<EnumDecl>(d)) {
            auto en = ed->en;
            if (!matches(en->qname)) continue;
            show(DeclDetail(en), en->doc);
            if (name.empty()) continue;
            for (auto &v : en->variants) {
                Append(s, "    ", v.name, v.has_payload ? " {" : "", "\n");
                comment(v.doc, 8);
                fields(v.fields, 8);
                if (v.has_payload) s += "    }\n";
            }
        } else if (auto ad = Is<AliasDecl>(d)) {
            auto al = ad->al;
            if (matches(al->qname)) show(DeclDetail(al), al->doc);
        } else if (auto vd = Is<VarDecl>(d)) {
            for (auto leaf : vd->names) {
                auto qname = ast.QualifiedName(vd->ns, leaf);
                if (!matches(qname)) continue;
                string header;
                if (vd->reusable) header = vd->reusable == RU_SLICES ? "reusable[] " : "reusable ";
                Append(header, VarKeyword(vd), qname);
                if (vd->type) Append(header, ": ", TypeText(vd->type));
                show(header, vd->doc);
            }
        }
    }
    return s;
}

#if defined(__SANITIZE_ADDRESS__)
    #define GOOSE_ASAN 1
#elif defined(__has_feature)
    #if __has_feature(address_sanitizer)
        #define GOOSE_ASAN 1
    #endif
#endif

int Main(int argc, char **argv) {
    auto exe = ExePath(argv[0]);
    // The verb forms, `goose run|build|check|doc|fetch|format|toolchain|version|help ...`.
    // A first argument that is none of them is read as an option or a file,
    // as it always was, so `goose foo.goose` is `goose run foo.goose`.
    string verb;
    auto firstarg = 1;
    if (argc > 1) {
        string v = argv[1];
        for (auto known : VERBS)
            if (v == known) {
                verb = v;
                firstarg = 2;
            }
    }
    // Errors and warnings in color on a terminal (--color changes it).
    stderrcolor = StderrColor(false);
    auto wantsdeps = false;
    // --help anywhere before a `--` is the help on the command given, or on
    // all of them when none is; --version likewise prints the version.
    for (int i = firstarg; i < argc; i++) {
        string arg = argv[i];
        if (arg == "--") break;
        if (arg == "--depfile") wantsdeps = true;
        if (arg == "--help" || arg == "-h") {
            fputs(HelpText(verb).c_str(), stdout);
            return 0;
        }
        if (arg == "--version" && (verb.empty() || verb == "version")) verb = "version";
    }
    // A first word that is no command, no option and no file is a command
    // mistyped, not a program: `goose biuld x.goose`.
    if (verb.empty() && argc > 1 && argv[1][0] != '-') {
        string v = argv[1];
        if (v.find_first_of("/\\.") == string::npos && !PathExists(v)) {
            string near;
            for (auto known : VERBS)
                if (EditDistance(v, known) <= 2 && near.empty()) near = known;
            fprintf(stderr, "goose: unknown command %s%s (goose help lists the commands)\n", v.c_str(),
                    near.empty() ? "" : cat(": did you mean ", near, "?").c_str());
            return 1;
        }
    }
    if (verb == "completion") {
        auto shell = argc > 2 ? string(argv[2]) : string();
        auto script = CompletionScript(shell);
        if (script.empty() || argc > 3) {
            fprintf(stderr, "goose completion takes bash, zsh, fish or powershell%s\n",
                    shell.empty() ? "" : cat(", not ", shell).c_str());
            return 1;
        }
        fputs(script.c_str(), stdout);
        return 0;
    }
    if (verb == "help") {
        auto topic = argc > 2 ? string(argv[2]) : string();
        if (topic == "--man") {
            fputs(ManPage().c_str(), stdout);
            return 0;
        }
        auto help = HelpText(topic);
        if (help.empty()) {
            fprintf(stderr, "no help on %s: goose help lists the commands\n", topic.c_str());
            return 1;
        }
        fputs(help.c_str(), stdout);
        return 0;
    }
    if (verb == "version") {
        printf("goose %s (runtime %s)\n", CompilerVersion(), RuntimeVersion().c_str());
        return 0;
    }
    if (verb == "lsp") return RunLsp(exe, vector<string>(argv + firstarg, argv + argc));
    if (verb == "format") return RunFormat(vector<string>(argv + firstarg, argv + argc));
    string outname, headername, stdlibdir, shaderfile, shadersource, dumpfile, depfile;
    string docmodule, docsource;
    auto dump = false, dumpdocs = false, tokens = false, parseonly = false, specs = false;
    auto nocgen = false;
    auto roundtrip = false, multitest = false;
    auto nobce = false, bcetest = false, bcelines = false, norfcheck = false;
    auto reverseindep = false;
    auto simdreport = false;
    auto claims = false, claimsjson = false;
    string claimssince;
    // --simd: the instruction-set level the program is built for and the
    // highest it has versions for (ParseSimdLevels).
    auto simdmin = 0, simdmax = 2;
    auto noelide = false;
    auto stacks = false;
    auto stats = false;
    auto forcejit = false, standalone = false, shared = false;
    size_t splitn = 1;    // Compile generated C in up to this many parallel units.
    bool splitoption = false;
    auto json = false, refresh = false, debug = false, verbose = false, dryrun = false;
    auto debuginfo = false;   // -g: --debug, and the C built for stepping the Goose source.
    auto jsondiag = false;
    string ccrequest, docname;
    // The inlining at its highest: what a run or build defaults to
    // (DEFAULTOPTLEVEL, optimize.h). The C compiler optimizes whatever the
    // level, unless --debug (Builder::CFlags).
    // -g keeps every function as a frame of its own: no inlining,
    // unless an -O asks for it.
    auto optlevel = -1;
    vector<string> cdefines, progargs, includenames, files;
    for (int i = firstarg; i < argc; i++) {
        string arg = argv[i];
        if (verb == "doc" && !arg.empty() && arg[0] == '-' &&
            arg != "--stdlib" && arg != "--offline" && arg != "--color") {
            fprintf(stderr, "unknown option for goose doc: %s (goose help doc lists them)\n", arg.c_str());
            return 1;
        }
        // Everything past `--` belongs to the program being run, not here.
        if (arg == "--") {
            for (int j = i + 1; j < argc; j++) progargs.push_back(argv[j]);
            break;
        }
        // These actions return from the argument loop itself, even if
        // --depfile would have come later.
        if (wantsdeps && (arg == "--emit-runtime" || arg == "--gen-runtime-header" ||
                          (arg.starts_with("--") && arg.ends_with("-link")))) {
            fprintf(stderr, "--depfile requires C output (-o out.c) for a single program\n");
            return 1;
        }
        if (arg == "--dump") dump = true;
        else if (arg == "--tokens") tokens = true;
        else if (arg == "--parse") parseonly = true;
        else if (arg == "--roundtrip") roundtrip = true;
        else if (arg == "--dump-file" && i + 1 < argc) dumpfile = argv[++i];
        else if (arg == "--specs") specs = true;
        else if (arg == "--stacks") stacks = true;
        else if (arg == "--stack-reserve" && i + 1 < argc) {
            uint64_t size;
            // A whole page at least, 64 KB being the largest a platform
            // uses: the runtime rounds a reservation down to whole pages.
            if (!ParseSize(argv[++i], size) || size < (64ull << 10) || size > (1ull << 48)) {
                fprintf(stderr, "--stack-reserve takes a size from 64 KB to 256 TB (2^48, "
                                "goose_spec.md 10.4), with an optional K, M, G or T suffix: %s\n",
                        argv[i]);
                return 1;
            }
            cdefines.push_back(cat("GS_STACK_RESERVE=", size, "ull"));
        }
        else if (arg == "--check") nocgen = true;
        else if (arg == "--diagnostics" && i + 1 < argc) {
            string how = argv[++i];
            if (how != "json" && how != "text") {
                fprintf(stderr, "--diagnostics takes json or text, not %s\n", how.c_str());
                return 1;
            }
            jsondiag = how == "json";
        }
        else if (arg == "--no-bce") nobce = true;
        else if (arg == "--reverse-independent") reverseindep = true;
        else if (arg == "--bce-test") bcetest = true;
        else if (arg == "--bce-lines") bcelines = true;
        else if (arg == "--simd-report") simdreport = true;
        else if (arg == "--claims") claims = true;
        else if (arg == "--claims-json") claims = claimsjson = true;
        else if (arg == "--claims-since") {
            if (i + 1 >= argc || !*argv[i + 1]) {
                fprintf(stderr, "--claims-since takes a file that --claims-json wrote\n");
                return 1;
            }
            claimssince = argv[++i];
        }
        else if (arg == "--simd") {
            if (i + 1 >= argc || !ParseSimdLevels(argv[i + 1], simdmin, simdmax)) {
                fprintf(stderr, "--simd takes sse2, avx2, avx512 or native, with a + after it for "
                                "that instruction set and the ones above it%s%s\n",
                        i + 1 < argc ? ": " : "", i + 1 < argc ? argv[i + 1] : "");
                return 1;
            }
            i++;
        }
        // Unsound; a measurement aid only (see CodeGen::norfcheck).
        else if (arg == "--unsafe-no-rf-check") norfcheck = true;
        // A reference for testing (see CodeGen::noelide).
        else if (arg == "--no-copy-elision") noelide = true;
        else if (arg == "--jit") forcejit = true;
        else if (arg == "--standalone") standalone = true;
        else if (arg == "--shared") shared = true;
        else if (arg == "--split") {
            splitoption = true;
            if (i + 1 >= argc) {
                fprintf(stderr, "--split takes a number of C units from 1 to 32\n");
                return 1;
            }
            string_view n = argv[++i];
            auto [end, ec] = std::from_chars(n.data(), n.data() + n.size(), splitn);
            if (ec != std::errc() || end != n.data() + n.size() || splitn < 1 || splitn > 32) {
                fprintf(stderr, "--split takes a number of C units from 1 to 32\n");
                return 1;
            }
        }
        else if (arg == "--multi-test") multitest = true;
        else if (arg == "--gen-runtime-header") {
            try {
                GenRuntimeHeader(exe.c_str());
            } catch (CompileError &e) {
                PrintDiagnosticText(e.msg);
                return 1;
            }
            return 0;
        }
        else if (arg == "--emit-runtime" && i + 1 < argc) {
            auto path = argv[++i];
            auto src = RuntimeObjectSource();
            if (!WriteFileChecked(path, src)) {
                fprintf(stderr, "cannot write output file: %s\n", path);
                return 1;
            }
            printf("wrote %s (%d bytes)\n", path, (int)src.size());
            return 0;
        }
        // Hidden: what a shader compiles to, without a program around it.
        else if (arg == "--compile-shader" && i + 1 < argc) shaderfile = argv[++i];
        else if (arg == "--shader-source" && i + 1 < argc) shadersource = argv[++i];
        // `--<name>-link msvc|cc`: the response file of a blessed package
        // compiled into this compiler (builtin.h).
        else if (arg.size() > 7 && arg.rfind("--", 0) == 0 &&
                 arg.compare(arg.size() - 5, 5, "-link") == 0 && i + 1 < argc) {
            try {
                auto style = argv[++i];
                auto path = BuiltinLinkFile(arg.substr(2, arg.size() - 7), style, DirOf(exe));
                printf("%s\n", path.c_str());
            } catch (CompileError &e) {
                PrintDiagnosticText(e.msg);
                return 1;
            }
            return 0;
        }
        else if (arg == "-O0") optlevel = 0;
        else if (arg == "-O1") optlevel = 1;
        else if (arg == "-O2") optlevel = 2;
        else if (arg == "-o" && i + 1 < argc) outname = argv[++i];
        else if (arg == "--header" && i + 1 < argc) headername = argv[++i];
        else if (arg == "--depfile") {
            if (!depfile.empty() || i + 1 == argc || !*argv[i + 1] || *argv[i + 1] == '-') {
                fprintf(stderr, "--depfile takes one output path, once\n");
                return 1;
            }
            depfile = argv[++i];
        }
        else if (arg == "--include" && i + 1 < argc) includenames.push_back(argv[++i]);
        else if (arg == "--stdlib" && i + 1 < argc) stdlibdir = argv[++i];
        else if (arg == "--cc" && i + 1 < argc) ccrequest = argv[++i];
        else if (arg == "--json") json = true;
        else if (arg == "--refresh") refresh = true;
        else if (arg == "--debug" || arg == "-g" || arg == "--debug-info") {
            if (arg != "--debug") debuginfo = true;
            if (!debug) cdefines.push_back("GS_DEBUG=1");
            debug = true;
        }
        else if (arg == "-v") verbose = true;
        else if (arg == "--stats") stats = true;
        else if (arg == "--color" && i + 1 < argc) {
            string when = argv[++i];
            if (when != "auto" && when != "always" && when != "never") {
                fprintf(stderr, "--color takes auto, always or never, not %s\n", when.c_str());
                return 1;
            }
            stderrcolor = when == "always" ? StderrColor(true) : when == "auto" && StderrColor(false);
        }
        else if (arg == "--dry-run") dryrun = true;
        else if (arg == "--update") package_update = true;
        else if (arg == "--offline") package_nofetch = true;
        else if (arg == "--dump-docs") dumpdocs = true;
        // A -D lands in the generated C itself rather than on some backend's
        // command line, so a JIT run and a compiled one see the same source.
        else if (arg == "-D" && i + 1 < argc) cdefines.push_back(argv[++i]);
        else if (arg.rfind("-D", 0) == 0 && arg.size() > 2) cdefines.push_back(arg.substr(2));
        else if (!arg.empty() && arg[0] == '-') {
            fprintf(stderr, "unknown option: %s (goose --help lists them)\n", arg.c_str());
            return 1;
        }
        else files.push_back(arg);
    }
    if (dryrun && verb != "build") {
        fprintf(stderr, "--dry-run is an option of goose build\n");
        return 1;
    }
    if (splitoption && verb != "build") {
        fprintf(stderr, "--split is an option of goose build\n");
        return 1;
    }
    if (!depfile.empty() && (!verb.empty() || outname.empty() || files.size() != 1 ||
        multitest || forcejit || nocgen || tokens || parseonly || dump || dumpdocs ||
        !dumpfile.empty() || !shaderfile.empty())) {
        fprintf(stderr, "--depfile requires C output (-o out.c) for a single program\n");
        return 1;
    }
    if (verbose || dryrun) ProgressPlain();
    if (verb == "toolchain") {
        try {
            auto tools = FindTools(ccrequest, refresh);
            // The modules a program can import without a build: those of
            // the blessed packages compiled in.
            vector<string> builtin;
            for (auto &e : BlessedTable())
                if (BuiltinLookup(e.package)) builtin.push_back(e.import);
            fputs(ToolsReport(tools, json, builtin).c_str(), stdout);
            return tools.havecc ? 0 : 1;
        } catch (CompileError &e) {
            PrintDiagnosticText(e.msg);
            return 1;
        }
    }
    if (shared && verb != "build") {
        fprintf(stderr, "--shared is an option of goose build\n");
        return 1;
    }
    // What `goose build` builds with; its -o names the executable or shared
    // library, and the C goes to the program's build directory (build.h).
    BuildOptions buildopts;
    string builddir;
    if (verb == "run") {
        if (!outname.empty()) {
            fprintf(stderr, "goose run takes no -o: it compiles and runs the program in this "
                            "process\n");
            return 1;
        }
        forcejit = true;
    } else if (verb == "check") {
        nocgen = true;
    } else if (verb == "doc") {
        package_nofetch = true;
        if (files.size() > 2 || (files.size() == 2 && files.back().empty())) {
            fprintf(stderr, "goose doc takes a file and optionally one qualified name\n");
            return 1;
        }
        if (files.size() == 2) {
            docname = files.back();
            files.pop_back();
        }
    } else if (verb == "fetch") {
        // Parsing is what fetches: every package the root declares is
        // fetched as its entry is reached.
        parseonly = true;
    } else if (verb == "build") {
        if (dryrun) package_nofetch = true;
        if (multitest || (!headername.empty() && !shared)) {
            fprintf(stderr, "goose build takes one program, and --header only with --shared; "
                            "the flag form (-o out.c) writes the C for a C host\n");
            return 1;
        }
        if (shared) standalone = true;
        buildopts = BuildOptions { debug, verbose, dryrun, standalone, shared, outname, simdmin };
        outname.clear();
    }
    // --simd reaches the C as runtime.h's two macros, whoever compiles it:
    // the highest level with versions, and the level its flags must give.
    if (simdmax < 2) cdefines.push_back(cat("GS_SIMD=", simdmax));
    if (simdmin > 0) cdefines.push_back(cat("GS_SIMD_MIN=", simdmin));
    if (splitn > 1 && (standalone || shared || forcejit ||
                       nocgen || multitest || parseonly || tokens || dump || dumpdocs)) {
        fprintf(stderr, "--split requires a goose build with a separate runtime\n");
        return 1;
    }
    if (splitn > 1) {
        for (auto &d : cdefines) {
            auto name = d.substr(0, d.find('='));
            if (name == "GS_SPLIT_OWNER" || name == "GS_PROGRAM_SHARED") {
                fprintf(stderr, "--split reserves the C define %s\n", name.c_str());
                return 1;
            }
        }
    }
    if (files.size() > 1 && !multitest) {
        fprintf(stderr, "multiple input files given\n");
        return 1;
    }
    if (!shaderfile.empty()) {
        try {
            auto blob = CompileShaderFile(shaderfile);
            if (optlevel > 0) {
                auto tool = FindSpirvOpt();
                if (!tool.path.empty()) {
                    ShaderOptStats st;
                    if (!OptimizeShaderBlob(blob, tool, st) && !st.warn.empty())
                        fprintf(stderr, "warning: spirv-opt failed on %s (%s); keeping unoptimized SPIR-V\n",
                                shaderfile.c_str(), st.warn.c_str());
                }
            }
            DumpShaderBlob(blob, shadersource);
        } catch (CompileError &e) {
            PrintDiagnosticText(e.msg);
            return 1;
        }
        return 0;
    }
    if (files.empty()) {
        auto help = HelpText(verb);
        fprintf(stderr, "%s\n%s\n", help.substr(0, help.find("\n\n") + 1).c_str(),
                verb.empty() ? "goose --help lists the commands and common options."
                             : cat("goose ", verb, " --help lists its options.").c_str());
        return 1;
    }
    if (verb == "doc" && !FileExists(files[0]) && !files[0].ends_with(".goose")) {
        docmodule = files[0];
        docsource = cat("import ", docmodule, ";\n");
    }
    // With no output file the program is compiled into this process and run,
    // which is what --jit asks for explicitly; a build writes the C to its
    // build directory instead.
    auto jit = verb != "build" && (forcejit || outname.empty());
    if (!headername.empty() && (jit || multitest)) {
        fprintf(stderr, "--header requires C output for a single input file\n");
        return 1;
    }
    // A header is for a C host, which supplies its own main and starts the
    // program through goose_init (and may end it through goose_exit).
    auto library = !headername.empty() || shared;
    if (multitest && (tokens || !dumpfile.empty() || !progargs.empty() ||
                      (!outname.empty() && outname.find('%') == string::npos) ||
                      (jit && !nocgen && !parseonly && !dump))) {
        fprintf(stderr, "--multi-test runs no programs and writes no dump files: it takes "
                        "--check, --parse, --dump or an -o with a %%, and no --tokens, "
                        "--dump-file, --jit or program arguments\n");
        return 1;
    }
    // Reserve stdout for program output or JSON when either is requested.
    auto msgs = jit || jsondiag || claimsjson ? stderr : stdout;
    auto claimsout = (jit && !nocgen) || jsondiag ? stderr : stdout;
    // The file being compiled, the C file it goes to, if any, and the
    // --include headers as that C file names them.
    string filename, outfile;
    vector<string> includes;
    vector<string> cfiles;  // The C units of this build, including the owner first.
    // What a JIT run compiles and starts, once the compile produced it.
    string program;
    // The program's Ast outlives the compile: a build and a JIT run read
    // its packages, for the native parts the program needs (native.h).
    unique_ptr<Ast> astp;
    #ifndef GOOSE_ASAN
        // The process ends soon after the last use of the nodes, which takes
        // back their memory faster than freeing them one by one.
        struct Leave {
            unique_ptr<Ast> &ast;
            ~Leave() { (void)ast.release(); }
        } leave { astp };
    #endif
    vector<int> nativepkgs;
    // The compile's diagnostics as data (--diagnostics json): the warnings
    // as they come, then the error's.
    vector<Diagnostic> found;
    auto compile = [&]() -> int {
        if (tokens) {
            DumpTokens(filename);
            return 0;
        }
        astp = make_unique<Ast>();
        if ((!outfile.empty() && !nocgen) || !dumpfile.empty()) astp->embeddedinputs = make_unique<set<string>>();
        if (jsondiag) astp->sink = [&](const Diagnostic &d) { found.push_back(d); };
        auto stdlibdirs = StdlibDirs(stdlibdir, exe);
        SourceProvider sources;
        if (!docmodule.empty())
            sources = [&](const string &path) -> const string * {
                return path == filename ? &docsource : nullptr;
            };
        ParseProgram(*astp, filename, stdlibdirs, DirOf(exe), sources);
        // The parser reported what it recovered from as it went; nothing
        // further is asked of a program with a syntax error.
        if (!astp->errors.empty()) return 1;
        if (verb == "doc") {
            auto s = DescribeApi(*astp, docname, docmodule.empty() ? 0 : 1,
                                 !docmodule.empty());
            if (!docname.empty() && s.empty())
                throw CompileError { cat("no declaration named ", docname, " in ",
                                         docmodule.empty() ? filename : docmodule,
                                         " or its imports") };
            fputs(s.c_str(), stdout);
            return 0;
        }
        if (dumpdocs) {
            string s;
            DumpDocs(*astp, s);
            fputs(s.c_str(), stdout);
            return 0;
        }
        if (dump) {
            // Dump is parse-level output: no name resolution or typecheck,
            // so parse-only test files can roundtrip, and every name shows
            // as written.
            string s;
            astp->Dump(s);
            fputs(s.c_str(), stdout);
            return 0;
        }
        // Check all destinations together before writing any of them.
        string mapfile;
        vector<pair<string, string>> outputs;
        if (!outfile.empty() && !parseonly && !nocgen) {
            if (debuginfo) {
                mapfile = outfile.size() > 2 && outfile.ends_with(".c")
                              ? outfile.substr(0, outfile.size() - 2) : outfile;
                mapfile += ".debug.json";
            }
            outputs = { { "C output", outfile }, { "--header", headername },
                        { "debug map", mapfile }, { "--depfile", depfile } };
            if (verb == "build")
                outputs.emplace_back("build output", BuildOutput(filename, buildopts, astp->packages[0].output));
        }
        // The dump as --dump prints it, taken before resolution. The checker
        // discovers embedded inputs that the dump must leave intact.
        string dumped;
        if (roundtrip || !dumpfile.empty()) astp->Dump(dumped);
        if (!dumpfile.empty()) outputs.emplace_back("--dump-file", dumpfile);
        auto prepareoutputs = [&] {
            CheckOutputs(*astp, includes, outputs);
            if (!dryrun && !dumpfile.empty() && !WriteFileChecked(dumpfile, dumped))
                throw CompileError { cat("cannot write dump file: ", dumpfile) };
        };
        // Ahead of the work, for a path that is wrong.
        auto earlier = claimssince.empty() ? Json() : LoadClaims(claimssince);
        ResolveTypeNames(*astp);
        // As after the parse, which an unknown type name is part of.
        if (!astp->errors.empty()) return 1;
        // With --stats, printed by every run that gets this far, so that one
        // which goes on to fail says by itself which side of resolution it
        // failed on.
        if (stats) fprintf(msgs, "parsed ok: %d top-level declarations, %d file(s)\n",
                (int)astp->topdecls.size(), (int)astp->sources.size());
        // After resolution, so that a program that does not resolve fails as
        // it would without --roundtrip.
        if (roundtrip) {
            CheckRoundtrip(dumped, dumpfile.empty() ? cat(filename, ".dump") : dumpfile,
                           stdlibdirs, DirOf(exe));
            if (stats) fprintf(msgs, "roundtrip ok: %d bytes of dump\n", (int)dumped.size());
        }
        if (parseonly) {
            prepareoutputs();
            return 0;
        }
        auto &ast = TypeCheckProgram(astp, library, nocgen);
        // A split build knows its full set of output paths only after
        // code generation has grouped the specializations into units.
        if (splitn == 1 || !ast.errors.empty()) prepareoutputs();
        // The checker reported the errors it went on past, root by root.
        if (!ast.errors.empty()) return 1;
        if (optlevel < 0) optlevel = debuginfo ? 0 : DEFAULTOPTLEVEL;
        map<FnSpec *, BCE::Effects> written;
        if (!nobce) written = BCE::RefuteAll(ast);
        Optimizer opt(ast, optlevel);
        if (specs) {
            string s;
            opt.DumpSpecs(s);
            fputs(s.c_str(), claimsjson || jsondiag ? stderr : stdout);
        }
        if (stats) fprintf(msgs, "typechecked ok: %d specialization(s), %d struct/%d enum instance(s); "
                "optimized -O%d: %d inlined, %d base case(s), %d folded, %d propagated, "
                "%d tail loop(s), %d reassociated\n",
                (int)ast.fnspecs.size(), (int)ast.structinsts.size(),
                (int)ast.enuminsts.size(), optlevel, opt.inlined, opt.basecases,
                opt.folded, opt.propagated, opt.tailloops, opt.reassociated);
        BCE bce(ast);
        auto reports = claims || !claimssince.empty();
        bce.explain = reports && !nobce;
        bce.written = std::move(written);
        if (!nobce) {
            bce.RunAll();
            if (stats) fprintf(msgs, "bce: elided %d/%d index and %d/%d slice checks, "
                    "%d/%d other checks\n",
                    bce.idxelided, bce.idxtotal, bce.slelided, bce.sltotal,
                    bce.abelided, bce.abtotal);
            // Beside what the generated C aborts on (RefuseAborts), where a
            // function claims that nothing does.
            if (!bce.claimfails.empty() && !bce.ClaimsNoAbort()) throw bce.ClaimError();
        } else {
            set<string_view> warned;
            auto warn = [&](string_view claim) {
                if (!claim.empty() && warned.insert(claim).second)
                    ast.Warn(DiagLoc {}, cat(claim, " is not verified under --no-bce"));
            };
            for (auto sf : ast.functions) {
                // Importing std alone should not trigger a warning.
                if (ast.StdlibFile(sf->line.fileidx)) continue;
                warn(sf->WrittenClaim());
                if (sf->promise) warn("ensures");
            }
        }
        // Per-line outcomes, for comparing two builds of the pass.
        if (bcelines)
            for (auto &[where, counts] : bce.lineout)
                fprintf(msgs, "bce-line: %s:%d: %d elided, %d kept\n",
                        ast.sources[where.first].first.c_str(), where.second,
                        counts.first, counts.second);
        if (bcelines)
            for (auto &l : bce.loops)
                fprintf(msgs, "loop-line: %s:%d: %s\n",
                        ast.sources[l.f->line.fileidx].first.c_str(), l.f->line.line,
                        l.why.empty() ? "independent" : l.why.c_str());
        if (reverseindep)
            for (auto &l : bce.loops) l.f->backwards = l.f->indep;
        if (bcetest) {
            auto fails = bce.VerifyAnnotations();
            if (fails) {
                fprintf(stderr, "bce-test: %d annotation failure(s)\n", fails);
                return 1;
            }
            fprintf(msgs, "bce-test: all annotations verified\n");
        }
        // The C backend decides which fixed values live on data stacks.
        // A check of an outlined loop needs its frame analysis but no C.
        auto checkonly = nocgen && !stacks && !simdreport && !reports && !bce.ClaimsNoAbort();
        if (checkonly && !ast.hasoutlinedloops) return 0;
        // Release `goose build`: optimize embedded SPIR-V with spirv-opt when
        // installed (skipped for --debug, -O0, --dry-run, JIT and checks).
        if (verb == "build" && !debug && optlevel > 0 && !nocgen && !dryrun)
            OptimizeShaders(ast, verbose || stats, msgs);
        // Sidecar headers share --include's position after generated types.
        // They belong to every loaded package, not just those with a native
        // part: a header-only adapter needs no separate compilation or loading.
        for (auto &pkg : ast.packages)
            includes.insert(includes.end(), pkg.cheaders.begin(), pkg.cheaders.end());
        // A quoted include resolves against the including file's own directory
        // first, so the --include headers are written relative to where the .c
        // goes: the generated file then compiles wherever the tree sits,
        // instead of carrying this machine's absolute paths. A name that is
        // not a file from here is one the C compiler is meant to find on its
        // own include path, and is left alone. A JIT run has no file to be
        // relative to and resolves them from the working directory, so keep
        // the unrewritten list for it even when -o is also given.
        // Headers may define private C state, which must not be replicated
        // across units.
        if (splitn > 1 && !includes.empty())
            throw CompileError { "--split does not support --include or c_headers" };
        auto file_includes = includes;
        if (!outfile.empty())
            for (auto &inc : file_includes)
                if (FileExists(inc)) inc = RelativeTo(inc, DirOf(outfile));
        // The extern-support runtime is written against the generated types,
        // so it goes in after them rather than up front.
        string_view runtime_ext_text;
        for (auto &rf : runtime_files)
            if (string_view(rf.name) == "runtime_ext.h") runtime_ext_text = rf.text;
        auto stackcfg = StackConfigOf(cdefines);
        CodeGen cg(ast, runtime_ext_text, norfcheck, library, shared,
                   stackcfg.maxstacks, noelide, debuginfo, splitn > 1, simdreport, checkonly,
                   reports || bce.ClaimsNoAbort());
        if (checkonly) return 0;
        bce.RefuseAborts(cg.abortsites);
        if (!bce.claimfails.empty()) throw bce.ClaimError();
        if (reports) {
            Claims report(ast, bce, cg.abortsites);
            if (claims)
                fputs((claimsjson ? report.JsonText(optlevel) : report.Text()).c_str(), claimsout);
            // Beside a report, stdout is the report's.
            if (!claimssince.empty())
                fputs(ClaimsSince(report, earlier, optlevel).Text().c_str(), claims ? stderr : claimsout);
        }
        if (stacks) cg.StackReport(msgs, stackcfg);
        // The packages whose native parts the program needs, which a JIT
        // run takes functions from and a build links: its own, when it has
        // one, and every package an extern fn it calls was declared in,
        // each before the packages it requires, which is the order a
        // linker resolves their archives in.
        nativepkgs = NativePackagesUsed(ast, cg.usedexterns);
        // Assemble: compiler-set feature defines, the embedded runtime, then
        // the generated program. A program built with a separate runtime
        // holds what runtime.h has of it and the extern support's
        // declarations; a standalone one holds all of it.
        auto assemble = [&](bool separate, bool embedded = false, bool resetlines = true) {
            string out = cat("/* Generated by the Goose compiler from ", filename,
                             ". Do not edit.\n"
                             "   Names from the program carry a _g suffix, which keeps them clear of\n"
                             "   the C keywords, of the runtime's gs_ names and of whatever this\n"
                             "   platform's headers declare; a namespaced name ns::x is ns_x_g followed\n"
                             "   by the namespace's length. An --include header names them that way.",
                             separate ? "\n   Link it with the runtime that `goose --emit-runtime` "
                                        "writes. */\n\n#define GS_SEPARATE_RUNTIME 1\n"
                                      + (embedded ? string() :
                                         "#define GS_RUNTIME_VERSION " + RuntimeVersion() + "\n")
                                      : " */\n\n",
                             cg.predefs);
            // -D goes into the source rather than onto a backend's command
            // line, so both backends compile the same text.
            for (auto &d : cdefines) {
                auto eq = d.find('=');
                Append(out, "#define ", eq == string::npos ? d : d.substr(0, eq), " ",
                       eq == string::npos ? string("1") : d.substr(eq + 1), "\n");
            }
            if (cg.splitbuild)
                Append(out, "#ifdef GS_SPLIT_OWNER\n#define GS_PROGRAM_SHARED\n"
                            "#else\n#define GS_PROGRAM_SHARED extern\n#endif\n");
            if (embedded)
                Append(out, "#define GS_EMBEDDED_JIT 1\n",
                       RuntimeSections({ "jit_c.h" }));
            auto incsec = CodeGen::IncludeSection(embedded ? includes : file_includes);
            // The lane layer's intrinsics, for a program with a lowered loop
            // built by a C compiler that takes them (TinyCC does not).
            auto lanes = cg.spmdlowered && !embedded ? LanesFor(cg.result) : string();
            if (separate)
                Append(out, RuntimeSections({ "runtime.h" }), lanes, cg.head,
                       RuntimeSections({ "runtime_ext.h" }), incsec, cg.result);
            else
                Append(out, RuntimeSections({ "runtime.h" }), lanes,
                       RuntimeSections({ "runtime_impl.h", "runtime_threads.h" }),
                       cg.head, RuntimeSections({ "runtime_ext.h", "runtime_os.h" }), incsec,
                       cg.result);
            if (embedded)
                Append(out, "\nvoid gs_jit_cleanup(void) { gs_aligned_free(gs_stks); gs_stks = NULL; "
                            "gs_nstks = 0; }\n");
            // -g's #line directives hand the C back to the C file
            // after each function, by the name it is compiled under.
            if (debuginfo && resetlines) {
                std::error_code ec;
                auto cfile = outfile.empty() ? cat(PathStem(filename), ".c")
                    : filesystem::absolute(filesystem::path(outfile), ec).lexically_normal()
                          .generic_string();
                out = CodeGen::ResetLines(out, cfile);
            }
            return out;
        };
        if (!outfile.empty() && !nocgen) {
            cfiles.push_back(outfile);
            constexpr auto headerfile = "goose_split_decls.h";
            string splitheader;
            if (splitn > 1) {
                // Derive siblings from the full owner name: a root named
                // goose_split_1.goose must not collide with unit 1.
                for (size_t u = 1; u < min(splitn, cg.splitranges.size()); u++) {
                    cfiles.push_back(cat(outfile, ".part.", u, ".c"));
                    outputs.emplace_back("split C output", cfiles.back());
                }
                if (cfiles.size() > 1) {
                    splitheader = cat(builddir, "/", headerfile);
                    outputs.emplace_back("split C header", splitheader);
                }
                prepareoutputs();
            }
            if (dryrun) return 0;
            auto out = assemble(!standalone, false, !cg.splitbuild);
            // A failed depfile must not leave the build target looking fresh.
            if (!depfile.empty()) {
                auto rule = DependencyRule(ast, outfile);
                if (!WriteFileMakingDirs(depfile, rule))
                    throw CompileError { cat("cannot write dependency file: ", depfile) };
            }
            auto write = [&](const string &path, const string &text) {
                if (!WriteFileMakingDirs(path, text))
                    throw CompileError { cat("cannot write output file: ", path) };
            };
            auto resetunit = [&](const string &path, string text) {
                if (!debuginfo) return text;
                std::error_code ec;
                auto abs = filesystem::absolute(filesystem::path(path), ec).lexically_normal()
                               .generic_string();
                return CodeGen::ResetLines(text, abs);
            };
            if (!cg.splitbuild) {
                write(outfile, out);
            } else {
                // MergeSpecs has recorded the final ranges of complete
                // specializations, including each SIMD group. All other
                // code (helper definitions and entry points) stays together
                // in the owner file. The common part declares shared data.
                auto n = cfiles.size();
                if (n == 1) {
                    write(outfile, resetunit(outfile, cat("#define GS_SPLIT_OWNER 1\n", out)));
                } else {
                    auto codeat = out.size() - cg.code.size();
                    using Range = pair<size_t, size_t>;
                    vector<vector<Range>> units(n);
                    size_t from = 0;
                    size_t done = 0;
                    for (auto [begin, end] : cg.splitranges) {
                        assert(from <= begin && begin < end && end <= cg.code.size());
                        if (from < begin) {
                            units[0].emplace_back(from, begin);
                            done += begin - from;
                        }
                        from = end;
                    }
                    if (from < cg.code.size()) {
                        units[0].emplace_back(from, cg.code.size());
                        done += cg.code.size() - from;
                    }
                    size_t last = 0;
                    for (auto [begin, end] : cg.splitranges) {
                        auto mid = done + (end - begin) / 2;
                        while (last + 1 < n &&
                               mid >= cg.code.size() * (last + 1) / n)
                            last++;
                        units[last].emplace_back(begin, end);
                        done += end - begin;
                    }
                    write(splitheader, out.substr(0, codeat));
                    for (size_t u = 0; u < n; u++) {
                        string unit = cat(u == 0 ? "#define GS_SPLIT_OWNER 1\n" : "",
                                          "#include \"", headerfile, "\"\n");
                        sort(units[u].begin(), units[u].end());
                        for (auto [begin, end] : units[u])
                            unit.append(cg.code, begin, end - begin);
                        write(cfiles[u], resetunit(cfiles[u], std::move(unit)));
                    }
                    if (stats) fprintf(msgs, "split generated C into %zu units\n", n);
                }
            }
            if (debuginfo) {
                if (!WriteFileMakingDirs(mapfile, cg.DebugMap()))
                    throw CompileError { cat("cannot write output file: ", mapfile) };
            }
            if (stats) fprintf(msgs, "wrote %s (%d bytes)\n", outfile.c_str(), (int)out.size());
        }
        if (!headername.empty() && !nocgen) {
            auto header = cg.ExportHeader();
            if (!WriteFileMakingDirs(headername, header))
                throw CompileError { cat("cannot write export header: ", headername) };
            if (stats) fprintf(msgs, "wrote %s (%d bytes)\n", headername.c_str(), (int)header.size());
        }
        if (jit && !nocgen) {
            // TinyCC's in-memory runner rejects a thread-local section, and
            // the runtime keeps each worker's data stacks in one.
            if (cg.usesthreads)
                throw CompileError { "JIT mode does not support threads yet (TinyCC cannot "
                                     "place thread-local storage in an in-memory run); "
                                     "compile with -o and a C compiler instead" };
            program = assemble(true, true);
        }
        return 0;
    };
    // The C toolchain everything this command builds is built with, found
    // when first needed: the native parts, the runtime object and the link
    // have to agree on it.
    Toolchain tc;
    string tcwhy;
    bool tclooked = false, havetc = false;
    auto findtc = [&] {
        if (!tclooked) havetc = FindToolchain(ccrequest, tc, tcwhy);
        tclooked = true;
        if (!havetc) throw CompileError { tcwhy };
    };
    auto run = [&](const string &file) -> int {
        filename = file;
        outfile = outname;
        if (multitest && !outfile.empty()) {
            auto base = file.substr(file.find_last_of("/\\") + 1);
            auto stem = base.substr(0, base.find_last_of('.'));
            for (auto pos = outfile.find('%'); pos != string::npos;
                 pos = outfile.find('%', pos + stem.size()))
                outfile.replace(pos, 1, stem);
        }
        includes = includenames;
        if (verb == "build") {
            builddir = ProgramBuildDir(file);
            outfile = cat(builddir, "/", PathStem(file), ".c");
            // The C is written far from where the command was given, so a
            // header named relative to here is named relative to nowhere
            // else: absolute, and the C names it relative to itself.
            for (auto &inc : includes)
                if (FileExists(inc)) inc = AbsolutePath(inc);
        }
        cfiles.clear();
        auto measure = splitoption && stats && !nocgen && !dryrun;
        program.clear();
        astp.reset();
        nativepkgs.clear();
        found.clear();
        auto attempt = [&]() -> int {
            if (verb == "build" && !dryrun) {
                std::error_code ec;
                filesystem::create_directories(filesystem::path(builddir), ec);
                if (ec) throw CompileError { cat("cannot create the build directory ", builddir) };
            }
            if (measure || splitn > 1) findtc();
            if (splitn > 1) splitn = min(splitn, (size_t)max(1u, thread::hardware_concurrency()));
            // The compile has a thread of its own. The program a JIT run
            // starts runs back on this one, the main thread, which a window
            // on macOS has to be made on, and whose stack the link reserves
            // as large as the compile thread's where the platform lets it
            // (CMakeLists.txt).
            using BuildClock = chrono::steady_clock;
            auto start = measure ? BuildClock::now() : BuildClock::time_point {};
            auto code = RunOnCompilerStack(compile);
            if (code) return code;
            if (verb == "build") {
                if (cfiles.empty()) return 0;
                auto nativebegin = measure ? BuildClock::now() : BuildClock::time_point {};
                // The native parts first, so that the link can take their
                // response files: a builtin package's from the compiler's
                // build, the others' built now.
                findtc();
                Builder b { tc, buildopts, msgs };
                vector<string> rsps;
                for (auto pkg : nativepkgs) {
                    auto &p = astp->packages[pkg];
                    if (p.builtin >= 0) {
                        rsps.push_back(BuiltinPackageLinkFile(builtin_packages[p.builtin],
                                                              tc.style, DirOf(exe)));
                        continue;
                    }
                    NativeBuild nb;
                    if (!BuildNativePart(*astp, pkg, filename, b, false, nb)) return 1;
                    rsps.push_back(nb.rsp);
                }
                auto result = BuildExecutable(filename, outfile, cfiles, builddir, tc, buildopts,
                                              msgs, rsps, astp->packages[0].output);
                if (measure && !result) {
                    auto end = BuildClock::now();
                    fprintf(msgs, "build phases: goose=%.6f native=%.6f\n",
                            chrono::duration<double>(nativebegin - start).count(),
                            chrono::duration<double>(end - nativebegin).count());
                }
                return result;
            }
            if (program.empty()) return code;
            // The native parts the program reaches hand the run their
            // functions by name: a builtin package's from the table compiled
            // in with it, the others' from libraries built now and loaded.
            vector<pair<string, const void *>> symbols;
            BuildOptions jitopts;
            jitopts.verbose = verbose;
            for (auto pkg : nativepkgs) {
                auto &p = astp->packages[pkg];
                if (p.builtin >= 0) {
                    if (auto table = builtin_packages[p.builtin].symbols)
                        for (auto e = table(); e->name; e++) symbols.emplace_back(e->name, e->addr);
                    continue;
                }
                findtc();
                Builder b { tc, jitopts, msgs };
                NativeBuild nb;
                if (!BuildNativePart(*astp, pkg, filename, b, true, nb)) return 1;
                string err;
                if (!LoadSharedSymbols(nb.jitlib, symbols, err)) {
                    fprintf(stderr, "cannot load the package %s's library: %s\n", p.name.c_str(),
                            err.c_str());
                    return 1;
                }
            }
            // TinyCC's parser recurses as deep as the C nests, so TinyCC
            // compiles on a compile thread's stack as well: a Linux main
            // thread has only `ulimit -s`.
            TCCState *jit = nullptr;
            RunOnCompilerStack([&]() -> int {
                jit = CompileJit(program, JitLibPath(DirOf(exe)), symbols, debuginfo);
                return 0;
            });
            // The program shares this process, so its exit code becomes ours
            // and whatever it wrote is already on the same streams.
            fflush(msgs);
            return RunJit(jit, filename, progargs);
        };
        auto code = 0;
        try {
            code = attempt();
        } catch (CompileError &e) {
            if (!jsondiag) PrintDiagnosticText(e.msg);
            // A driver's error has no place in the program: its text is all
            // there is to report.
            if (e.diags.empty()) {
                Diagnostic d;
                d.message = d.text = e.msg;
                found.push_back(std::move(d));
            } else {
                found.insert(found.end(), e.diags.begin(), e.diags.end());
            }
            code = 1;
        }
        if (jsondiag) fputs(DiagnosticsJson(found, astp.get()).c_str(), stdout);
        return code;
    };
    if (!multitest) return run(files[0]);
    // Each file has an Ast and a compile thread of its own, which is all the
    // state a compile has. The mark goes after a line break of its own, so a
    // reader drops the one before it and gets what the file printed exactly.
    // Whatever is not a CompileError ends the process, as it would a run on
    // the file alone; a reader then has no mark for that file or any after.
    for (auto &file : files) {
        auto code = run(file);
        for (auto f : { stdout, stderr }) {
            fflush(f);
            fprintf(f, "\n%s %d %s\n", MULTIMARK, code, file.c_str());
            fflush(f);
        }
    }
    return 0;
}

}  // namespace goose

// The thread the compile runs on. The system headers come after the whole
// compiler, so that none of their macros reach it.
#ifdef _WIN32
    #define WIN32_LEAN_AND_MEAN
    #define NOMINMAX
    #include <windows.h>
    #include <process.h>
    #include <io.h>
    #include <fcntl.h>
#else
    #include <pthread.h>
    #include <unistd.h>
    #ifdef __APPLE__
        #include <mach-o/dyld.h>
    #endif
#endif

namespace goose {

// The language server's streams carry bytes with Content-Length counts,
// which the text mode Windows gives them, translating line breaks, would
// put off.
void SetBinaryStdio() {
    #ifdef _WIN32
        _setmode(_fileno(stdin), _O_BINARY);
        _setmode(_fileno(stdout), _O_BINARY);
    #endif
}

// The running executable's path with links resolved, so that what is found
// relative to the compiler (the standard library, the runtime sources) is found
// however it was started: by a path, through PATH or through a link to it.
// argv[0] where the system cannot say.
string ExePath(const char *argv0) {
    #ifdef _WIN32
        char path[4096];
        auto n = GetModuleFileNameA(nullptr, path, sizeof path);
        if (n && n < sizeof path) return string(path, n);
    #elif defined(__linux__)
        char path[4096];
        auto n = readlink("/proc/self/exe", path, sizeof path);
        if (n > 0 && (size_t)n < sizeof path) return string(path, (size_t)n);
    #elif defined(__APPLE__)
        char path[4096];
        uint32_t size = sizeof path;
        if (_NSGetExecutablePath(path, &size) == 0) {
            if (auto resolved = realpath(path, nullptr)) {
                string s = resolved;
                free(resolved);
                return s;
            }
        }
    #endif
    return argv0;
}

// The compile's native stack: address space reserved up front, of which only
// what a program's depth reaches is ever committed. A call on the compile-time
// call path takes about 30 KB of it in an MSVC Debug build, whose frames are
// the largest, and a third of that in a clang -O3 one. The typechecker stops at
// stackfloor, STACKHEADROOM short of the end, which leaves room for the frames
// a body nests below its last check and for reporting the error.
//
// A compiler built with AddressSanitizer gets half: when an exception leaves
// frames behind, ASan's runtime clears their shadow only if they span under
// 64 MB, and past that it reports errors in the memory later frames reuse.
#ifdef GOOSE_ASAN
    constexpr size_t COMPILERSTACK = (size_t)64 << 20;
#else
    constexpr size_t COMPILERSTACK = (size_t)128 << 20;
#endif
constexpr size_t STACKHEADROOM = (size_t)4 << 20;

struct CompilerThread {
    const function<int()> &fn;
    int code = 0;
    exception_ptr failure;

    void Run() {
        stackfloor = StackPointer() - (COMPILERSTACK - STACKHEADROOM);
        try {
            code = fn();
        } catch (...) {
            failure = current_exception();
        }
    }
};

#ifdef _WIN32
static unsigned __stdcall CompilerThreadMain(void *t) {
    ((CompilerThread *)t)->Run();
    return 0;
}
#else
static void *CompilerThreadMain(void *t) {
    ((CompilerThread *)t)->Run();
    return nullptr;
}
#endif

// Runs fn on a thread with a COMPILERSTACK stack, and returns or throws here
// what it returned or threw. Where no such thread can be had, fn runs on this
// one, and nothing checks its depth.
int RunOnCompilerStack(const function<int()> &fn) {
    CompilerThread t { fn };
    #ifdef _WIN32
        // Without the flag, the size would be committed rather than reserved.
        auto h = (HANDLE)_beginthreadex(nullptr, (unsigned)COMPILERSTACK, CompilerThreadMain,
                                        &t, STACK_SIZE_PARAM_IS_A_RESERVATION, nullptr);
        if (!h) return fn();
        WaitForSingleObject(h, INFINITE);
        CloseHandle(h);
    #else
        pthread_attr_t attr;
        pthread_t th;
        if (pthread_attr_init(&attr)) return fn();
        auto failed = pthread_attr_setstacksize(&attr, COMPILERSTACK) ||
                      pthread_create(&th, &attr, CompilerThreadMain, &t);
        pthread_attr_destroy(&attr);
        if (failed) return fn();
        pthread_join(th, nullptr);
    #endif
    if (t.failure) rethrow_exception(t.failure);
    return t.code;
}

}  // namespace goose

// Defined by the runtime (runtime_impl.h). Linux raises the soft stack
// limit; everywhere else it does nothing.
extern "C" void gs_raise_main_stack(void);

#ifdef __GLIBC__
// The compile thread makes many small allocations and frees few of them. A
// heap of its own would ask the kernel for every few pages it grows by, so
// it shares the main one, which grows in large steps, and in huge pages
// where the system gives them on request.
static void TuneAllocator() {
    constexpr uintptr_t STEP = (uintptr_t)64 << 20, HUGEPAGE = (uintptr_t)2 << 20;
    mallopt(M_ARENA_MAX, 1);
    mallopt(M_TOP_PAD, (int)STEP);
    mallopt(M_TRIM_THRESHOLD, INT_MAX);
    // The first block the heap has no room for makes it grow.
    auto before = (uintptr_t)sbrk(0);
    void *volatile block = malloc(128000);
    free(block);
    auto end = (uintptr_t)sbrk(0);
    auto begin = (std::max(before, end - STEP) + HUGEPAGE - 1) & ~(HUGEPAGE - 1);
    if (begin < end) madvise((void *)begin, end - begin, MADV_HUGEPAGE);
}
#endif

int main(int argc, char **argv) {
    #ifdef __GLIBC__
        TuneAllocator();
    #endif
    // Before anything that runs on this thread, including a JIT program,
    // whose runtime records the stack bounds from the limit in force then.
    gs_raise_main_stack();
    #ifdef _MSC_VER
        // Asserts and aborts go to stderr and exit, never a dialog, so failing
        // debug runs terminate cleanly under test automation.
        _set_abort_behavior(0, _WRITE_ABORT_MSG | _CALL_REPORTFAULT);
        _CrtSetReportMode(_CRT_ASSERT, _CRTDBG_MODE_FILE);
        _CrtSetReportFile(_CRT_ASSERT, _CRTDBG_FILE_STDERR);
        _CrtSetReportMode(_CRT_ERROR, _CRTDBG_MODE_FILE);
        _CrtSetReportFile(_CRT_ERROR, _CRTDBG_FILE_STDERR);
    #endif
    return goose::Main(argc, argv);
}
