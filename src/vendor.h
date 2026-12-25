// Goose compiler — a relocatable snapshot of a program's Git packages.
// Resolution is shared with ordinary builds; only Git checkouts are exported.
#pragma once

namespace goose {

inline string VendorGit(const string &git, const string &dir, const vector<string> &args) {
    vector<string> argv { git, "-c", "core.longpaths=true", "-C", dir };
    argv.insert(argv.end(), args.begin(), args.end());
    auto r = RunProcess(argv, "", false, false);
    if (!r.started || r.code != 0)
        throw CompileError { cat(CommandLineText(argv), "\n", AsShown(r.output)) };
    return r.output;
}

// Export the index, not the directory: build products, .git, and untracked
// files (including ignored files) never get copied. Guard against a modified
// cache or uninitialized gitlink being recorded as the named commit.
inline string VendorCheckout(const string &git, const string &dir, const string &out,
                             vector<filesystem::path> &links, const string &expected = {}) {
    if (!PathExists(cat(dir, "/.git")))
        throw CompileError { cat("missing Git checkout at ", dir, "; fetch its submodules first") };
    auto head = FirstLine(VendorGit(git, dir, { "rev-parse", "--verify", "HEAD" }));
    if (!expected.empty() && head != expected)
        throw CompileError { cat("submodule ", dir, " is at ", head, ", expected ", expected) };
    if (!VendorGit(git, dir, { "status", "--porcelain", "--untracked-files=no",
                               "--ignore-submodules=all" }).empty())
        throw CompileError { cat("cannot vendor modified checkout: ", dir) };

    vector<pair<string, string>> submodules;
    auto tree = VendorGit(git, dir, { "ls-tree", "-rz", "--full-tree", "HEAD" });
    for (size_t pos = 0; pos < tree.size();) {
        auto end = tree.find('\0', pos), tab = tree.find('\t', pos);
        if (end == string::npos || tab >= end)
            throw CompileError { cat("invalid Git tree listing in ", dir) };
        auto header = tree.substr(pos, tab - pos);
        auto path = tree.substr(tab + 1, end - tab - 1);
        // A backslash in a Unix filename becomes a separator on Windows.
        if (path.find('\\') != string::npos || path.find(':') != string::npos)
            throw CompileError { cat("cannot vendor a non-portable path: ", path) };
        if (header.starts_with("160000 commit "))
            submodules.emplace_back(path, header.substr(14));
        else if (header.starts_with("120000 blob "))
            links.emplace_back(filesystem::path(out) / path);
        else if (!header.starts_with("100644 blob ") && !header.starts_with("100755 blob "))
            throw CompileError { cat("cannot vendor ", path, " in ", dir,
                                     ": unsupported Git tree entry: ", header) };
        pos = end + 1;
    }
    std::error_code ec;
    filesystem::create_directories(out, ec);
    if (ec) throw CompileError { cat("cannot create ", out, ": ", ec.message()) };
    VendorGit(git, dir, { "-c", "core.symlinks=true", "checkout-index", "--all", "--ignore-skip-worktree-bits",
                          cat("--prefix=", PackageDir(out)) });
    for (auto &[path, commit] : submodules)
        VendorCheckout(git, cat(dir, "/", path), cat(out, "/", path), links, commit);
    return head;
}

// Verify the actual exported links, including chains and directory links, after
// the submodule trees exist. Absolute or escaping links would change meaning
// when moved; a platform that cannot create the link must not substitute text.
inline void CheckVendorLinks(const string &root, const vector<filesystem::path> &links) {
    std::error_code ec;
    auto base = filesystem::canonical(root, ec);
    for (auto &link : links) {
        auto target = filesystem::read_symlink(link, ec);
        auto text = target.generic_string();
        if (ec || target.has_root_path() || text.find_first_of("\\:") != string::npos)
            throw CompileError { cat("cannot vendor a non-relative symbolic link: ", link.string()) };
        auto actual = filesystem::canonical(link, ec);
        auto rel = actual.lexically_relative(base);
        auto lexical = (link.parent_path() / target).lexically_normal().lexically_relative(
            filesystem::path(root));
        if (ec || rel.empty() || *rel.begin() == ".." || lexical.empty() || *lexical.begin() == "..")
            throw CompileError { cat("vendored symbolic link must resolve inside the package: ", link.string()) };
    }
}

// Resolve imports from the snapshot itself: an untracked dependency cannot
// slip through, and a concurrent --update cannot change a package between
// parsing it and copying it. Claim a new directory exclusively, and publish
// the manifest only after the last package and import have succeeded.
struct VendorWriter {
    string out, git;
    map<string, VendoredPackage> packages;
    bool complete = false;

    explicit VendorWriter(const string &output) : out(CanonicalPath(output)), git(FindOnPath("git")) {
        std::error_code ec;
        if (!filesystem::create_directory(out, ec))
            throw CompileError { cat("cannot create new vendor directory ", out, ": ",
                                     ec ? ec.message() : "destination already exists") };
    }
    ~VendorWriter() {
        if (!complete) {
            std::error_code ec;
            filesystem::remove_all(out, ec);   // Never follows symbolic links.
        }
    }

    string Add(const PackageSource &source, const string &name) {
        if (git.empty()) throw CompileError { "goose vendor needs Git on PATH" };
        auto dir = GitCacheDir(source), dest = cat(out, "/", name);
        FileLock lock(dir + ".lock", cat("waiting for another goose fetching the package ", name));
        vector<filesystem::path> links;
        auto commit = VendorCheckout(git, dir, dest, links);
        CheckVendorPin(name, source.ref, commit);
        CheckVendorLinks(dest, links);
        packages.emplace(name, VendoredPackage { source.url, source.ref, commit });
        return PackageDir(dest);
    }

    void Finish() {
        string manifest = "{\n  \"version\": 1,\n  \"packages\": [";
        bool first = true;
        for (auto &[name, p] : packages) {
            Append(manifest, first ? "\n" : ",\n", "    {\"name\": ");
            JsonQuote(manifest, name);
            manifest += ", \"url\": ";
            JsonQuote(manifest, p.url);
            manifest += ", \"ref\": ";
            JsonQuote(manifest, p.ref);
            manifest += ", \"commit\": ";
            JsonQuote(manifest, p.commit);
            manifest += "}";
            first = false;
        }
        manifest += first ? "]\n}\n" : "\n  ]\n}\n";
        auto file = cat(out, "/goose-vendor.json");
        if (!WriteFileChecked(file, manifest)) throw CompileError { cat("cannot write ", file) };
        complete = true;
    }
};

}  // namespace goose
