// Goose compiler — packages (docs/design/packages.md §4): what a sourced
// import, `import name from "source";`, names, and where that package's
// files are. A path source is a directory used in place, relative to the
// file that wrote it; a git source is fetched into GOOSE_HOME (§4.6).
#pragma once

namespace goose {

// In main.cpp.
string RelativeTo(const string &path, const string &dir);

struct PackageSource {
    string text;        // As written.
    bool ispath = false;
    string dir;         // A path source: the package's root, absolute, forward slashes, trailing /.
    string url, ref;    // A git source: what git clones, and the tag, branch or commit.
};

inline string ForwardSlashes(string path) {
    for (auto &c : path) if (c == '\\') c = '/';
    return path;
}

// `dir` absolute, with forward slashes and one trailing slash.
// A path as the compiler names a file, absolute with forward slashes and
// no `.` or `..` components, and the key two spellings of one file share:
// the same, in lower case on Windows, whose file names are not case
// sensitive.
inline string CanonicalPath(const string &path) {
    return ForwardSlashes(AbsolutePath(path));
}
inline string PathKey(const string &path) {
    auto key = CanonicalPath(path);
    #ifdef _WIN32
        for (auto &c : key) c = (char)tolower((uint8_t)c);
    #endif
    return key;
}

inline string PackageDir(const string &dir) {
    auto abs = ForwardSlashes(AbsolutePath(dir));
    while (abs.size() > 1 && abs.back() == '/') abs.pop_back();
    return abs + "/";
}

inline bool IsAbsoluteSource(const string &text) {
    return (!text.empty() && (text[0] == '/' || text[0] == '\\')) ||
           (text.size() > 1 && text[1] == ':');
}

inline bool IsPathSource(const string &text) {
    return text == "." || text == ".." || text.rfind("./", 0) == 0 || text.rfind("../", 0) == 0 ||
           text.rfind(".\\", 0) == 0 || text.rfind("..\\", 0) == 0 || IsAbsoluteSource(text);
}

// Reads a source as written in a file in `fromdir`. A path is resolved from
// there; a git source is `host/owner/repo@ref`, `owner/repo@ref` for
// GitHub, or any URL git takes with `@ref` behind it. Throws for a shape
// that is neither.
inline PackageSource ParsePackageSource(const string &text, const string &fromdir) {
    PackageSource s;
    s.text = text;
    if (text.empty()) throw CompileError { "a package source is a path or a git repository" };
    if (IsPathSource(text)) {
        s.ispath = true;
        s.dir = PackageDir(IsAbsoluteSource(text) ? text : cat(fromdir, text));
        return s;
    }
    auto at = text.rfind('@');
    // A `user@host:` prefix is part of the URL, not the ref.
    if (at == string::npos || at == 0 || text.find(':', at) != string::npos)
        throw CompileError { cat("the git source ", text, " needs a ref: host/owner/repo@tag, "
                                 "@branch or @commit") };
    s.ref = text.substr(at + 1);
    auto repo = text.substr(0, at);
    if (repo.find("://") != string::npos || repo.find('@') != string::npos) {
        s.url = repo;
    } else {
        auto slashes = (int)std::count(repo.begin(), repo.end(), '/');
        if (slashes == 1) s.url = cat("https://github.com/", repo);
        else if (slashes >= 2) s.url = cat("https://", repo);
        else throw CompileError { cat("the git source ", text, " is not owner/repo@ref, "
                                      "host/owner/repo@ref or a URL") };
    }
    if (s.ref.empty() || s.url.empty())
        throw CompileError { cat("the git source ", text, " needs a repository and a ref") };
    if (s.url[0] == '-' || s.ref[0] == '-')
        throw CompileError { cat("the git source ", text, " has a repository or ref starting "
                                 "with '-', which git would take for an option") };
    // No git ref starts with '.', and the ref names a directory in the cache.
    if (s.ref[0] == '.')
        throw CompileError { cat("the git source ", text, " has a ref starting with '.', "
                                 "which no tag, branch or commit does") };
    return s;
}

// Whether two sources name the same place: the same directory, or the same
// repository (refs aside).
inline bool SameSource(const PackageSource &a, const PackageSource &b) {
    if (a.ispath != b.ispath) return false;
    return a.ispath ? a.dir == b.dir : a.url == b.url;
}

// --- fetching (§4.6) ------------------------------------------------------------

// `goose fetch --update`: refs that are not commits are fetched again.
inline bool package_update = false;
// `--offline`: nothing is fetched; a package whose checkout is not in the
// cache is an error at its import, which `goose fetch` resolves.
inline bool package_nofetch = false;

inline bool IsCommitHash(const string &ref) {
    if (ref.size() < 7 || ref.size() > 40) return false;
    for (auto c : ref) if (!isxdigit((unsigned char)c)) return false;
    return true;
}

// Where a git source is checked out: GOOSE_HOME/pkg/<host>/<owner>/<repo>/
// <ref> for the usual repository URL, and for any other URL (a file:// one,
// a deeper path) GOOSE_HOME/pkg/<repo>-<hash of the URL>/<ref>, which keeps
// the path short where Windows limits it. A commit is named by its first
// twelve digits.
inline string GitCacheKey(const PackageSource &s) {
    auto key = s.url;
    if (auto p = key.find("://"); p != string::npos) key = key.substr(p + 3);
    while (!key.empty() && key.back() == '/') key.pop_back();
    if (key.size() > 4 && key.compare(key.size() - 4, 4, ".git") == 0) key.resize(key.size() - 4);
    auto safe = true;
    for (auto c : key)
        if (!(isalnum((unsigned char)c) || c == '.' || c == '_' || c == '-' || c == '/')) safe = false;
    // A . or .. component would place the checkout outside pkg/.
    auto components = cat("/", key, "/");
    if (components.find("/./") != string::npos || components.find("/../") != string::npos)
        safe = false;
    if (!safe || std::count(key.begin(), key.end(), '/') != 2 || key[0] == '/') {
        auto repo = key.substr(key.find_last_of('/') + 1);
        for (auto &c : repo) if (!(isalnum((unsigned char)c) || c == '.' || c == '_' || c == '-')) c = '_';
        key = cat(repo.empty() ? "repo" : repo, "-", Hex8(s.url));
    }
    if (IsCommitHash(s.ref)) return cat(key, "/", s.ref.substr(0, 12));
    // Keep ordinary version tags readable. Escape separators, underscores
    // (ambiguous in older caches), case distinctions and reserved suffixes
    // so refs and the fetcher's own files never share a name.
    string ref;
    const char *hex = "0123456789abcdef";
    for (size_t i = 0; i < s.ref.size(); i++) {
        auto c = (unsigned char)s.ref[i];
        if ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-' ||
            (c == '.' && i + 1 < s.ref.size() && s.ref.compare(i, string::npos, ".tmp") &&
             s.ref.compare(i, string::npos, ".lock"))) {
            ref += (char)c;
        } else {
            ref += '~';
            ref += hex[c >> 4];
            ref += hex[c & 15];
        }
    }
    return cat(key, "/", ref);
}

inline string GitCacheDir(const PackageSource &s) {
    return cat(GooseHome(), "/pkg/", GitCacheKey(s));
}

// Reads the package's sidecar, `<name>.build` beside its entry, if there is
// one (§4.7): the C it compiles, where to find headers, what to define and
// link, or the CMake target to build; the directories that are none of its
// own; and for the program its executable's name. Lists take a _windows,
// _linux or _macos suffix for a platform's own part. Paths are relative to
// the package root.
inline void LoadSidecar(Package &pkg, bool isprogram) {
    pkg.sidecar = cat(pkg.root, pkg.name, ".build");
    auto bf = LoadBuildFile(pkg.sidecar, pkg.hassidecar);
    if (!pkg.hassidecar) return;
    const char *lists[] = { "c_sources", "c_include", "c_headers", "c_defines", "c_flags_cc",
                            "c_flags_msvc", "c_libs", "dylibs" };
    vector<string> known = { "cmake_target", "cmake_options", "main_thread_only", "exclude" };
    for (auto key : lists)
        for (auto suffix : { "", "_windows", "_linux", "_macos" }) known.push_back(cat(key, suffix));
    if (isprogram) known.push_back("output");
    bf.CheckKeys(known);
    #ifdef _WIN32
        const char *platform = "_windows";
    #elif defined(__APPLE__)
        const char *platform = "_macos";
    #else
        const char *platform = "_linux";
    #endif
    auto list = [&](const char *key, bool paths) {
        auto v = bf.Strings(key);
        for (auto &e : bf.Strings(cat(key, platform))) v.push_back(e);
        if (paths)
            for (auto &e : v)
                if (!IsAbsoluteSource(e)) e = ForwardSlashes(AbsolutePath(cat(pkg.root, e)));
        return v;
    };
    pkg.csources = list("c_sources", true);
    pkg.cincludes = list("c_include", true);
    pkg.cheaders = list("c_headers", true);
    pkg.cdefines = list("c_defines", false);
    pkg.cflags_cc = list("c_flags_cc", false);
    pkg.cflags_msvc = list("c_flags_msvc", false);
    pkg.clibs = list("c_libs", false);
    pkg.cmake_target = bf.Str("cmake_target");
    pkg.cmake_options = bf.Strings("cmake_options");
    pkg.main_thread_only = bf.Bool("main_thread_only");
    for (auto &e : bf.Strings("exclude")) pkg.exclude.push_back(PackageDir(cat(pkg.root, e)));
    if (isprogram) pkg.output = bf.Str("output");
    // dylibs maps a name the source's extern blocks use to the spelling
    // to open on every platform, and the suffixed lists on one; the
    // generated C carries all of them, the runtime picking its own. A name
    // no block declares is refused once every block is known (ParseProgram).
    for (auto suffix : { "", "_windows", "_linux", "_macos" }) {
        auto key = cat("dylibs", suffix);
        for (auto &e : bf.Strings(key)) {
            auto eq = e.find('=');
            if (eq == string::npos || eq == 0 || eq + 1 == e.size())
                throw CompileError { cat(pkg.sidecar, ": ", key, " entry \"", e,
                                         "\" is written name=spelling") };
            auto name = e.substr(0, eq), spelling = e.substr(eq + 1);
            auto it = std::find_if(pkg.dylibs.begin(), pkg.dylibs.end(),
                                   [&](auto &d) { return d.name == name; });
            if (it == pkg.dylibs.end()) it = pkg.dylibs.insert(it, DylibSpelling { name });
            auto &slot = *suffix ? it->On(suffix) : it->any;
            if (!slot.empty())
                throw CompileError { cat(pkg.sidecar, ": ", key, " maps ", name, " twice") };
            slot = spelling;
        }
    }
    if (!pkg.csources.empty() && !pkg.cmake_target.empty())
        throw CompileError { cat(pkg.sidecar, ": a package has either c_sources or a cmake_target") };
}

// Removes a directory tree. A git checkout holds read-only files, which
// Windows will not delete until they are writable.
inline void RemoveTree(const string &path) {
    std::error_code ec;
    filesystem::path p(path);
    if (!filesystem::exists(p, ec)) return;
    #ifdef _WIN32
        for (filesystem::recursive_directory_iterator it(p, ec), end; !ec && it != end;
             it.increment(ec)) {
            std::error_code pec;
            filesystem::permissions(it->path(), filesystem::perms::owner_write,
                                    filesystem::perm_options::add, pec);
        }
    #endif
    filesystem::remove_all(p, ec);
}

// What a terminal shows of `output`, where a carriage return alone starts
// the line over: the last of each line's redraws, as git prints progress.
inline string AsShown(const string &output) {
    string shown;
    for (size_t i = 0; i < output.size();) {
        auto end = output.find('\n', i);
        if (end == string::npos) end = output.size();
        auto line = output.substr(i, end - i);
        if (!line.empty() && line.back() == '\r') line.pop_back();
        Append(shown, line.substr(line.find_last_of('\r') + 1), end < output.size() ? "\n" : "");
        i = end + 1;
    }
    return shown;
}

// Runs git with `args`, and throws what it printed when it failed. A
// checkout in the cache can lie deep, past the path length Windows allows
// git by default. A checkout at a tag is detached by design, which git
// would otherwise explain even with -q.
inline void RunGit(const string &git, const vector<string> &args) {
    vector<string> argv = { git, "-c", "core.longpaths=true", "-c", "advice.detachedHead=false" };
    for (auto &a : args) argv.push_back(a);
    auto r = RunProcess(argv);
    if (r.started && r.code == 0) return;
    throw CompileError { cat(CommandLineText(argv), "\n", AsShown(r.output)) };
}

// The checkout of the git source `s` for the package `name`, fetched into
// the cache if it is not there (or, for a tag or branch, when --update asks
// for it again): a shallow clone at the ref, with its submodules, or a
// fetch of the one commit. An interrupted fetch leaves a .tmp directory,
// never a half checkout under the name. A lock beside it keeps concurrent
// fetches from removing or writing each other's temporary checkout.
inline string FetchPackage(const PackageSource &s, const string &name) {
    auto dir = GitCacheDir(s);
    std::error_code ec;
    auto have = filesystem::is_directory(filesystem::path(dir), ec);
    if (!have && package_nofetch)
        throw CompileError { cat("the package ", name, " from ", s.text, " is not fetched, and "
                                 "--offline fetches nothing: `goose fetch` fetches it") };
    auto update = have && package_update && !IsCommitHash(s.ref) && !package_nofetch;
    if (!have || update) {
        auto parent = filesystem::path(dir).parent_path();
        filesystem::create_directories(parent, ec);
        if (ec) throw CompileError { cat("cannot create ", parent.string(), ": ", ec.message()) };
        // The lock stays outside both the temporary and final checkout, so
        // cleanup and publication never remove a lock another process holds.
        FileLock lock(dir + ".lock", cat("waiting for another goose fetching the package ", name));
        have = filesystem::is_directory(filesystem::path(dir), ec);
        update = have && package_update && !IsCommitHash(s.ref);
        if (have && !update) return dir + "/";
        auto git = FindOnPath("git");
        if (git.empty())
            throw CompileError { cat("cannot find `git` on PATH, needed to fetch the package ", name,
                                     " from ", s.text, ". Install git, or clone that repository "
                                     "yourself and declare it as\n    import ", name,
                                     " from \"<the directory>\";") };
        ProgressStep step(cat(update ? "updating" : "fetching", " the package ", name, " from ", s.text),
                          true);
        // Quiet, but for the progress a live line can show.
        auto progress = ProgressLive() ? "--progress" : "--no-progress";
        try {
            if (update) {
                RunGit(git, { "-C", dir, "fetch", "-q", progress, "--depth", "1", "--", s.url,
                              s.ref });
                RunGit(git, { "-C", dir, "checkout", "-q", "--detach", "FETCH_HEAD" });
                RunGit(git, { "-C", dir, "submodule", "update", "-q", "--init", "--recursive",
                              "--depth", "1" });
            } else {
                auto tmp = dir + ".tmp";
                RemoveTree(tmp);
                try {
                    if (IsCommitHash(s.ref)) {
                        RunGit(git, { "init", "-q", tmp });
                        RunGit(git, { "-C", tmp, "fetch", "-q", progress, "--depth", "1", "--",
                                      s.url, s.ref });
                        RunGit(git, { "-C", tmp, "checkout", "-q", "--detach", "FETCH_HEAD" });
                        RunGit(git, { "-C", tmp, "submodule", "update", "-q", "--init",
                                      "--recursive", "--depth", "1" });
                    } else {
                        RunGit(git, { "clone", "-q", progress, "--depth", "1", "--branch", s.ref,
                                      "--recurse-submodules", "--shallow-submodules", "--", s.url,
                                      tmp });
                    }
                } catch (CompileError &) {
                    RemoveTree(tmp);
                    throw;
                }
                ec = RenamePath(tmp, dir);
                if (ec)
                    throw CompileError { cat("cannot move ", tmp, " to ", dir, ": ", ec.message()) };
            }
        } catch (CompileError &e) {
            throw CompileError { cat("cannot fetch the package ", name, " from ", s.text, ":\n",
                                     e.msg) };
        }
    }
    return dir + "/";
}

// An explicitly selected bundle replaces only Git checkouts. Keep comparing the
// original URL and ref: an entry with the right name is not enough.
struct VendoredPackage { string url, ref, commit; };

// A full commit pin and the exact revision recorded for it must agree.
// Short refs may also be tag names. A 40-digit abbreviation in a SHA-256
// checkout is consistent only if it is a prefix of the longer object ID.
inline void CheckVendorPin(const string &name, const string &ref, const string &commit) {
    if ((ref.size() != 40 && !(ref.size() == 64 && commit.size() == 64)) ||
        !all_of(ref.begin(), ref.end(), [](unsigned char c) { return isxdigit(c); })) return;
    if (ref.size() > commit.size() || !equal(ref.begin(), ref.end(), commit.begin(),
            [](unsigned char a, unsigned char b) { return tolower(a) == tolower(b); }))
        throw CompileError { cat("the vendored commit ", commit, " for ", name,
                                 " does not match its commit pin ", ref) };
}

struct VendorDirectory {
    string dir;
    map<string, VendoredPackage> packages;

    void Open(const string &path) {
        string text;
        auto file = cat(PackageDir(path), "goose-vendor.json");
        if (!LoadFile(file, text)) throw CompileError { cat("cannot read vendor manifest: ", file) };
        try {
            auto json = ParseJson(text);
            auto version = json.Get("version"), rows = json.Get("packages");
            if (!version || version->kind != Json::NUMBER || version->num != 1 ||
                !rows || rows->kind != Json::ARRAY)
                throw CompileError { "expected vendor manifest version 1 and a packages array" };
            map<string, VendoredPackage> entries;
            for (auto &r : rows->arr) {
                auto name = r.Str("name");
                VendoredPackage v { r.Str("url"), r.Str("ref"), r.Str("commit") };
                if (name.empty() || !IsIdentStart(name[0]) ||
                    !all_of(name.begin(), name.end(), IsIdentCont) || v.url.empty() || v.ref.empty() ||
                    (v.commit.size() != 40 && v.commit.size() != 64) ||
                    !all_of(v.commit.begin(), v.commit.end(), [](unsigned char c) { return isxdigit(c); }))
                    throw CompileError { "invalid vendor package entry" };
                CheckVendorPin(name, v.ref, v.commit);
                if (!entries.emplace(name, std::move(v)).second)
                    throw CompileError { cat("duplicate vendor package: ", name) };
            }
            packages = std::move(entries);
            dir = PackageDir(path);
        } catch (CompileError &e) {
            throw CompileError { cat(file, ": ", e.msg) };
        }
    }

    string Root(const PackageSource &s, const string &name) const {
        auto it = packages.find(name);
        if (it == packages.end())
            throw CompileError { cat("package ", name, " is missing from vendor directory ", dir) };
        if (it->second.url != s.url || it->second.ref != s.ref)
            throw CompileError { cat("vendored ", name, " is from ", it->second.url, "@",
                                     it->second.ref, ", not ", s.url, "@", s.ref) };
        return cat(dir, name, "/");
    }

    string CacheKey(const PackageSource &s, const string &name) const {
        return dir.empty() ? GitCacheKey(s)
                           : cat("vendor/", Hex8(PathKey(cat(dir, name))), "/", packages.at(name).commit);
    }
};
inline VendorDirectory package_vendor;

// The root directory of the package `name` from `source`: the directory
// itself for a path, the checkout in the cache for a git source; either
// must hold `<name>.goose`.
inline string PackageRoot(const PackageSource &source, const string &name) {
    string dir;
    if (source.ispath) {
        std::error_code ec;
        if (!filesystem::is_directory(filesystem::path(source.dir), ec))
            throw CompileError { cat("the package ", name, "'s source ", source.text,
                                     " is not a directory (", source.dir, ")") };
        dir = source.dir;
    } else {
        dir = package_vendor.dir.empty() ? FetchPackage(source, name) : package_vendor.Root(source, name);
    }
    if (!PathExists(cat(dir, name, ".goose")))
        throw CompileError { cat("the package ", name, " at ", dir, " has no ", name, ".goose") };
    return dir;
}

// The source as the root file in `rootdir` would write it, for the error
// that tells the root what to add: a path relative to there where that can
// be said, else as it is.
inline string SourceForRoot(const PackageSource &source, const string &rootdir) {
    if (!source.ispath) return source.text;
    auto rel = ForwardSlashes(RelativeTo(source.dir.substr(0, source.dir.size() - 1),
                                         PackageDir(rootdir.empty() ? string(".") : rootdir)));
    if (rel == source.dir.substr(0, source.dir.size() - 1)) return rel;   // No relative form.
    if (rel.rfind("../", 0) != 0 && rel.rfind("./", 0) != 0) rel = cat("./", rel);
    return rel;
}

}  // namespace goose
