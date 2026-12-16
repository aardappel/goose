// Goose compiler — the language server's workspace (docs/design/
// language_server.md §4): the documents the editor has open, served to the
// compiler before the disk; the roots, which are the programs analyzed
// (the entry files the editor configured, and the open files none of
// those reaches); when each is analyzed again; and the diagnostics
// published for a root's files.
#pragma once

namespace goose {

// In main.cpp.
vector<string> StdlibDirs(const string &stdlibdir, const string &exe);
void ParseProgram(Ast &ast, const string &rootpath, const vector<string> &stdlibdirs,
                  const string &exedir, const SourceProvider &sources);
int RunOnCompilerStack(const function<int()> &fn);

struct Document {
    string path;        // Canonical.
    string text;
};

// A module name a file under a directory gives: its path relative to that
// directory, without `.goose`, with each component checked as a name an
// import can spell. An import path is a list of identifiers, so a file or
// directory whose name is not one cannot be imported by name.
inline bool ModuleNameOfFile(string_view rel, string &name) {
    constexpr string_view ext = ".goose";
    if (rel.size() <= ext.size() || rel.substr(rel.size() - ext.size()) != ext) return false;
    rel.remove_suffix(ext.size());
    name.clear();
    for (size_t start = 0;;) {
        auto slash = rel.find('/', start);
        auto end = slash == string_view::npos ? rel.size() : slash;
        auto comp = rel.substr(start, end - start);
        if (comp.empty() || !IsIdentStart(comp[0])) return false;
        for (char c : comp)
            if (!IsIdentCont(c)) return false;
        if (LookupKeyword(comp) != T_IDENT) return false;
        if (!name.empty()) name += '.';
        name.append(comp);
        if (slash == string_view::npos) break;
        start = end + 1;
    }
    return true;
}

// The module names of the `.goose` files under a directory, dotted and
// relative to it. A directory that is missing or cannot be read contributes
// nothing; `readable`, where given, says whether the scan saw all of it.
inline vector<string> ScanModuleNames(const string &dir, bool *readable = nullptr) {
    vector<string> names;
    std::error_code ec;
    auto base = filesystem::path(dir);
    if (!filesystem::is_directory(base, ec)) {
        if (readable) *readable = false;
        return names;
    }
    auto complete = true;
    // An unreadable directory is skipped, not the walk around it: the
    // modules in its readable siblings are still offered.
    vector<filesystem::path> pending { base };
    while (!pending.empty()) {
        auto current = std::move(pending.back());
        pending.pop_back();
        std::error_code dec;
        filesystem::directory_iterator it(current, dec), end;
        if (dec) {
            complete = false;
            continue;
        }
        for (; !dec && it != end; it.increment(dec)) {
            std::error_code fec;
            auto p = it->path();
            auto isdir = it->is_directory(fec);
            if (fec) {
                complete = false;
                continue;
            }
            if (isdir) {
                // Do not follow a directory symlink, as the recursive walk
                // this replaces did not.
                auto link = it->is_symlink(fec);
                if (fec) complete = false;
                else if (!link) pending.push_back(std::move(p));
                continue;
            }
            auto isfile = it->is_regular_file(fec);
            if (fec) {
                complete = false;
                continue;
            }
            if (!isfile) continue;
            auto rel = p.lexically_relative(base).generic_string();
            string name;
            if (ModuleNameOfFile(rel, name)) names.push_back(std::move(name));
        }
        if (dec) complete = false;
    }
    if (readable) *readable = complete;
    sort(names.begin(), names.end());
    names.erase(unique(names.begin(), names.end()), names.end());
    return names;
}

// A diagnostic as the protocol's JSON. Its key, the range, severity and
// message it starts with, is what two roots' reports of one error in a
// file both reach share; the related lines after it, an instantiation
// chain, may differ by root.
struct PublishedDiagnostic {
    string json;
    size_t keylen = 0;
    string_view Key() const { return string_view(json).substr(0, keylen); }
};

struct Root {
    string path, key;               // CanonicalPath and PathKey.
    bool configured = false;        // An entry file the editor configured, else an open file.
    unique_ptr<Analysis> analysis;  // The latest that got past resolution, which queries read.
    set<string> files;              // Keys of the files the latest attempt reached.
    // The diagnostics the latest attempt gave each file it reached, by
    // URI, an empty list for one it found none in.
    map<string, vector<PublishedDiagnostic>> published;
    bool dirty = true;
    bool analysiscurrent = false;
    chrono::steady_clock::time_point due;

    // Whether the root is the file or its latest attempt reached it.
    bool Reaches(const string &k) const { return k == key || files.count(k) > 0; }
};

struct Workspace {
    Transport &rpc;
    string exe;
    vector<string> stdlibdirs;
    map<string, Document> open;     // By PathKey.
    // The module names of each directory scanned for completion, by the
    // directory's PathKey. The files' change notifications empty it, and the
    // open documents under a directory are added as they are read.
    map<string, vector<string>> modulecache;
    vector<unique_ptr<Root>> roots;
    // The commands the client runs itself, which code lenses may name: the
    // protocol has no way to ask, so its initialization options list them
    // (`commands`).
    set<string> clientcommands;
    // The refresh requests the client takes (`workspace/codeLens/refresh`,
    // `workspace/semanticTokens/refresh`, `workspace/inlayHint/refresh`),
    // and the id of the last request the server sent.
    vector<string> refreshes;
    int64_t requests = 0;
    // How long after the last change to a root's files it is analyzed again.
    static constexpr int DEBOUNCE_MS = 150;
    // The analyses let go of, and the thread that frees them (Reap).
    mutex reapm;
    condition_variable reapcv;
    deque<unique_ptr<Analysis>> reapq;
    bool reapstop = false;
    thread reaper;

    Workspace(Transport &r, const string &e, const string &stdlib) : rpc(r), exe(e) {
        stdlibdirs = StdlibDirs(stdlib, exe);
    }

    void InvalidateModules() { modulecache.clear(); }

    // The modules a directory offers an import: its `.goose` files, dotted
    // and relative to it, and the open documents under it that the disk does
    // not have yet, since an import reaches those too.
    vector<string> ModulesUnder(const string &dir) {
        if (dir.empty()) return {};
        auto root = PackageDir(dir);
        auto key = PathKey(root);
        if (key.empty()) return {};
        vector<string> names;
        if (auto it = modulecache.find(key); it != modulecache.end()) {
            names = it->second;
        } else {
            std::error_code ec;
            if (filesystem::is_directory(filesystem::path(root), ec)) {
                auto readable = false;
                names = ScanModuleNames(root, &readable);
                if (readable) modulecache.emplace(key, names);
            }
        }
        set<string> seen(names.begin(), names.end());
        // `root` is absolute, forward-slashed and ends in a separator, so
        // `key` is its case-folded form of the same length. Both paths are
        // normalized the same way; the relative name is taken from the
        // normalized full path, keeping the case the file has on disk.
        auto relative = [&](const string &path, string &rel) {
            auto full = CanonicalPath(path);
            auto fullkey = PathKey(full);
            if (full.size() <= root.size() || fullkey.compare(0, key.size(), key) != 0) return false;
            if (key.back() != '/' && fullkey[key.size()] != '/') return false;
            rel = full.substr(root.size());
            return true;
        };
        for (auto &[k, doc] : open) {
            string rel;
            if (!relative(doc.path, rel)) continue;
            string name;
            if (ModuleNameOfFile(rel, name) && seen.insert(name).second)
                names.push_back(std::move(name));
        }
        sort(names.begin(), names.end());
        return names;
    }

    ~Workspace() {
        {
            lock_guard<mutex> lock(reapm);
            reapstop = true;
        }
        reapcv.notify_all();
        if (reaper.joinable()) reaper.join();
    }

    // Frees an analysis a root no longer reads, on a thread of its own: a
    // large program's tree takes a tenth of the time to free that it took
    // to check, and the requests that follow a root's analysis (the
    // editor's refreshes among them) or a close would otherwise wait for
    // it. The Ast owns everything it frees, so the next analysis can run
    // meanwhile.
    void Reap(unique_ptr<Analysis> old) {
        if (!old) return;
        lock_guard<mutex> lock(reapm);
        reapq.push_back(std::move(old));
        if (!reaper.joinable())
            reaper = thread([this] {
                unique_lock<mutex> lock(reapm);
                for (;;) {
                    reapcv.wait(lock, [&] { return reapstop || !reapq.empty(); });
                    if (reapq.empty()) return;
                    auto a = std::move(reapq.front());
                    reapq.pop_front();
                    lock.unlock();
                    a.reset();
                    lock.lock();
                }
            });
        reapcv.notify_all();
    }

    // The editor's options: `entryFiles`, the programs to analyze, and
    // `stdlib`, the standard library's directory.
    void Configure(const Json *options) {
        if (!options || options->kind != Json::OBJECT) return;
        if (auto lib = options->Get("stdlib"); lib && lib->kind == Json::STRING && !lib->str.empty())
            stdlibdirs = StdlibDirs(lib->str, exe);
        InvalidateModules();
        if (auto entries = options->Get("entryFiles"); entries && entries->kind == Json::ARRAY) {
            set<string> keep;
            for (auto &e : entries->arr) {
                if (e.kind != Json::STRING || e.str.empty()) continue;
                auto key = PathKey(e.str);
                keep.insert(key);
                if (auto r = FindRoot(key)) r->configured = true;
                else AddRoot(e.str, true);
            }
            for (auto &r : roots)
                if (r->configured && !keep.count(r->key)) r->configured = false;
            PruneUnreached();
        }
        for (auto &r : roots) Dirty(*r, 0);
    }

    Root *FindRoot(const string &key) {
        for (auto &r : roots) if (r->key == key) return r.get();
        return nullptr;
    }

    Root *AddRoot(const string &path, bool configured) {
        auto r = make_unique<Root>();
        r->path = CanonicalPath(path);
        r->key = PathKey(path);
        r->configured = configured;
        Dirty(*r, 0);
        roots.push_back(std::move(r));
        return roots.back().get();
    }

    // A root goes; the files it reached keep the diagnostics the other
    // roots reaching them gave.
    void RemoveRoot(Root *root) {
        auto it = find_if(roots.begin(), roots.end(), [&](const unique_ptr<Root> &r) { return r.get() == root; });
        if (it == roots.end()) return;
        auto gone = std::move(*it);
        roots.erase(it);
        Reap(std::move(gone->analysis));
        for (auto &[uri, diags] : gone->published) PublishDiagnostics(uri);
    }

    bool Reached(const string &key) const {
        for (auto &r : roots) if (r->Reaches(key)) return true;
        return false;
    }

    // Every open file no root reaches becomes a root of its own: one just
    // opened, or one whose root went or stopped reaching it.
    void RootOpenFiles() {
        for (auto &[key, doc] : open) if (!Reached(key)) AddRoot(doc.path, false);
    }

    // An open-file root is dropped where a root reaches its file, which is
    // then checked as part of that program; where a root no longer
    // configured is open, it stays as an open file's root, else it goes.
    // An open file that only the roots gone reached gets a root again.
    void PruneUnreached() {
        for (size_t i = 0; i < roots.size();) {
            auto &r = *roots[i];
            auto reached = false;
            for (auto &o : roots) if (o.get() != &r && o->Reaches(r.key)) reached = true;
            if (!r.configured && (reached || !open.count(r.key))) RemoveRoot(&r);
            else i++;
        }
        RootOpenFiles();
    }

    void Dirty(Root &r, int delayms) {
        r.dirty = true;
        r.due = chrono::steady_clock::now() + chrono::milliseconds(delayms);
    }

    static bool AnalyzedTextMatches(const Root &r, const string &key, const string &text) {
        if (!r.analysiscurrent || !r.analysis || !r.analysis->ast) return false;
        auto f = r.analysis->FileOf(key);
        if (f < 0 || (size_t)f >= r.analysis->ast->sources.size()) return false;
        string_view sv(text);
        if (sv.size() >= 3 && sv.compare(0, 3, "\xEF\xBB\xBF") == 0) sv.remove_prefix(3);
        return sv == *r.analysis->ast->sources[(size_t)f].second;
    }

    // A file changed: every root reaching it is analyzed again; an open
    // file no root reaches becomes a root of its own.
    void Touch(const string &key) {
        for (auto &r : roots) if (r->Reaches(key)) Dirty(*r, DEBOUNCE_MS);
        RootOpenFiles();
    }

    // A closed or watched file's disk text changed (or could not be read):
    // dirty roots whose last analysis was incomplete or differs from disk.
    void TouchFromDisk(const string &path, const string &key) {
        if (any_of(roots.begin(), roots.end(),
                   [&](const unique_ptr<Root> &r) { return r->Reaches(key) || !r->analysiscurrent; })) {
            string disk;
            auto hasdisk = LoadSource(CanonicalPath(path), disk);
            for (auto &r : roots)
                if ((r->Reaches(key) || !r->analysiscurrent) && (!r->dirty || r->analysis) &&
                    (!hasdisk || !AnalyzedTextMatches(*r, key, disk)))
                    Dirty(*r, DEBOUNCE_MS);
        }
        RootOpenFiles();
    }

    void Open(const string &uri, const string &text) {
        auto path = PathOfUri(uri);
        auto canon = CanonicalPath(path);
        auto key = PathKey(path);
        open[key] = Document { canon, text };
        for (auto &r : roots)
            if (r->Reaches(key) && (!r->dirty || r->analysis) && !AnalyzedTextMatches(*r, key, text))
                Dirty(*r, DEBOUNCE_MS);
        RootOpenFiles();
        auto anydirty = false;
        for (auto &r : roots)
            if (r->Reaches(key) && r->dirty) { anydirty = true; break; }
        if (!anydirty) PublishDiagnostics(UriOfPath(canon));
    }

    // An incremental edit: the range (protocol positions) in `text` that
    // `replacement` replaces. Clamped to the text, like OffsetOfPosition.
    static string Splice(const string &text, const Json &range, const string &replacement) {
        TextIndex t;
        t.Index(text);
        auto pos = [&](const Json *p) {
            return t.OffsetOfPosition(JsonInt(p ? p->Get("line") : nullptr), JsonInt(p ? p->Get("character") : nullptr));
        };
        auto from = range.kind == Json::OBJECT ? pos(range.Get("start")) : 0;
        auto to = range.kind == Json::OBJECT ? pos(range.Get("end")) : text.size();
        from = min(from, text.size());
        to = min(max(to, from), text.size());
        auto out = text;
        return out.replace(from, to - from, replacement);
    }

    // Applies one didChange notification: every incremental edit (one with
    // a range) spliced into the overlay text in order, else the last full
    // text (textDocumentSync Full, and a client that batches a save behind
    // its edits), so that a client sending fragments never reads as the
    // whole file.
    void ChangeEdits(const string &uri, const Json &changes) {
        if (changes.kind != Json::ARRAY || changes.arr.empty()) return;
        auto key = PathKey(PathOfUri(uri));
        auto it = open.find(key);
        if (it == open.end()) return;
        auto changed = false;
        for (auto &c : changes.arr) {
            if (c.kind != Json::OBJECT) continue;
            string next;
            if (auto r = c.Get("range"); r && r->kind == Json::OBJECT)
                next = Splice(it->second.text, *r, JsonStr(c.Get("text")));
            else
                next = JsonStr(c.Get("text"));
            if (next != it->second.text) {
                it->second.text = std::move(next);
                changed = true;
            }
        }
        if (changed) Touch(key);
    }

    void Close(const string &uri) {
        auto path = PathOfUri(uri);
        auto key = PathKey(path);
        open.erase(key);
        // The closed buffer is a module only if the disk has it now.
        InvalidateModules();
        if (auto r = FindRoot(key); r && !r->configured) {
            RemoveRoot(r);
            RootOpenFiles();
        } else {
            TouchFromDisk(path, key);   // Its text is the disk's again.
        }
    }

    // The next moment an analysis is due, if any root is dirty.
    optional<chrono::steady_clock::time_point> NextDue() const {
        if (auto r = FirstDue()) return r->due;
        return nullopt;
    }

    // The dirty root due first, if any. Prefer configured roots that have
    // never been analyzed yet so they can prune open-file roots before those
    // run standalone.
    const Root *FirstDue() const {
        const Root *next = nullptr;
        auto better = [](const Root &cand, const Root &cur) {
            auto cpri = cand.configured && !cand.analysis;
            auto rpri = cur.configured && !cur.analysis;
            if (cpri != rpri) return cpri;
            return cand.due < cur.due;
        };
        for (auto &r : roots)
            if (r->dirty && (!next || better(*r, *next))) next = r.get();
        return next;
    }
    Root *FirstDue() { return const_cast<Root *>(static_cast<const Workspace *>(this)->FirstDue()); }

    // Analyzes the dirty root due first, if its time has come.
    bool AnalyzeDue() {
        auto next = FirstDue();
        if (!next || next->due > chrono::steady_clock::now()) return false;
        Analyze(*next);
        return true;
    }

    // Analyzes every dirty root now, its debounce not waited out, so that a
    // request is answered from the documents as they stand when it arrives
    // rather than from the analysis before their last change, or from none
    // yet. A change arriving after the request cancels none of these: the
    // request asks about the text before it.
    void Settle() {
        while (auto next = FirstDue()) Analyze(*next, false);
    }

    // The text of a file as the editor has it, else null for the disk's.
    const string *TextOf(const string &path) {
        auto it = open.find(PathKey(path));
        return it == open.end() ? nullptr : &it->second.text;
    }

    // One analysis of a root: the whole program as `check` sees it, from
    // the editor's buffers, fetching nothing. Its diagnostics are
    // published for every file it reached; one that got past resolution
    // replaces the analysis queries read. A cancelled one leaves the root
    // dirty for the next; one not cancellable runs to its end.
    void Analyze(Root &r, bool cancellable = true) {
        auto an = make_unique<Analysis>();
        an->ast = make_unique<Ast>();
        auto &ast = *an->ast;
        ast.cancel = cancellable ? &rpc.cancel : nullptr;
        ast.exemplars = true;
        ast.sink = [&](const Diagnostic &d) { an->diags.push_back(d); };
        SourceProvider sources = [&](const string &path) { return TextOf(path); };
        auto complete = false;   // Every import was found, and every file parsed.
        try {
            RunOnCompilerStack([&]() -> int {
                // The parser and the checker go on past the errors they
                // recover from, which the sink collects; the passes after
                // the check want a program without any.
                ParseProgram(ast, r.path, stdlibdirs, DirOf(exe), sources);
                ResolveTypeNames(ast);
                an->parsed = true;
                complete = ast.errors.empty();
                // The source's indexes stand on the tree as written, which
                // the check rewrites where it checks in place (a global's
                // initializer); the clones' on the tree as the checker left
                // it: the optimizer then rewrites the bodies, inlining calls
                // and dropping constants, and the nodes the features read
                // with them.
                an->IndexSource();
                TypeCheckProgram(ast, false, true);
                an->Build();
                if (!ast.errors.empty()) return 0;
                auto hascheckfree = any_of(ast.fnspecs.begin(), ast.fnspecs.end(),
                                           [](const FnSpec *sp) { return sp->body && sp->sf && sp->sf->checkfree; });
                if (hascheckfree) {
                    // At the level a run or build defaults to (DEFAULTOPTLEVEL),
                    // so that the checkfree verdicts here are theirs.
                    Optimizer opt(ast, DEFAULTOPTLEVEL);
                    BCE bce(ast);
                    bce.RunAll();
                    if (!bce.checkfreefails.empty()) throw bce.CheckfreeError();
                }
                return 0;
            });
        } catch (CompileError &e) {
            if (e.diags.empty()) {
                Diagnostic d;
                d.message = d.text = e.msg;
                an->diags.push_back(std::move(d));
            } else {
                an->diags.insert(an->diags.end(), e.diags.begin(), e.diags.end());
            }
        } catch (Cancelled &) {
            return;
        }
        r.dirty = false;
        r.analysiscurrent = complete;
        r.files.clear();
        for (auto &[path, text] : ast.sources) r.files.insert(PathKey(path));
        if (!an->indexed) an->IndexFiles();
        Publish(r, *an);
        if (an->parsed || !r.analysis) {
            if (!an->built) an->Build();
            Reap(std::move(r.analysis));
            r.analysis = std::move(an);
            // An editor asks for lenses, semantic tokens and inlay hints as
            // a file opens or changes, which may be before the analysis
            // answering it, and asks again only when told to.
            for (auto &method : refreshes) Request(method);
        }
        PruneUnreached();
    }

    // A request of the server's without parameters; the reply is ignored.
    void Request(const string &method) {
        JsonOut j;
        j.BeginObject();
        j.Member("jsonrpc", "2.0");
        j.Member("id", ++requests);
        j.Member("method", method);
        j.EndObject();
        rpc.Send(j.s);
    }

    // Where a file's queries are answered from: the analysis of the first
    // root (the configured ones first) that reached it.
    bool Locate(const string &key, Analysis *&an, int &fileidx) {
        for (auto configured : { true, false })
            for (auto &r : roots) {
                if (r->configured != configured || !r->analysis) continue;
                auto f = r->analysis->FileOf(key);
                if (f < 0) continue;
                an = r->analysis.get();
                fileidx = f;
                return true;
            }
        return false;
    }

    // --- diagnostics -----------------------------------------------------

    // A place as the protocol's range: where the compiler gave no end, the
    // name at the start, or one byte; where no column, the line's text.
    static void WriteRangeOf(JsonOut &j, const DiagLoc &w, const TextIndex &t) {
        auto line = max(0, w.line - 1);
        auto ltext = t.LineText(line);
        size_t sc = 0, ec = 0;
        auto eline = line;
        if (w.col > 0) {
            sc = min((size_t)(w.col - 1), ltext.size());
            if (w.endline > 0) {
                eline = max(0, w.endline - 1);
                ec = min((size_t)max(0, w.endcol - 1), t.LineText(eline).size());
            } else {
                auto len = t.NameLengthAt(t.linestarts[(size_t)min(line, t.Lines() - 1)] + sc);
                ec = min(sc + max<size_t>(len, 1), ltext.size());
                if (ec < sc) ec = sc;
            }
        } else {
            auto first = ltext.find_first_not_of(" \t");
            sc = first == string_view::npos ? 0 : first;
            ec = ltext.size();
        }
        j.Key("range");
        j.BeginObject();
        j.Key("start");
        j.BeginObject();
        j.Member("line", (int64_t)line);
        j.Member("character", (int64_t)ProtocolCol(ltext, sc));
        j.EndObject();
        j.Key("end");
        j.BeginObject();
        j.Member("line", (int64_t)eline);
        j.Member("character", (int64_t)ProtocolCol(t.LineText(eline), ec));
        j.EndObject();
        j.EndObject();
    }

    static PublishedDiagnostic RenderDiagnostic(const Diagnostic &d, const Analysis &an, int fileidx) {
        auto &files = an.files;
        JsonOut j;
        j.BeginObject();
        DiagLoc where = d.where;
        if (where.fileidx != fileidx) where = DiagLoc { fileidx, 1, 0, 0, 0 };
        WriteRangeOf(j, where, files[(size_t)fileidx].text);
        j.Member("severity", (int64_t)(d.warning ? 2 : 1));
        j.Member("source", "goose");
        // The related lines at no known place stay part of the message.
        auto message = d.message;
        for (auto &r : d.related)
            if (r.where.fileidx < 0 || r.where.fileidx >= (int)files.size() || r.where.line <= 0)
                Append(message, "\n", r.message);
        j.Member("message", message);
        PublishedDiagnostic p;
        p.keylen = j.s.size();
        auto any = false;
        for (auto &r : d.related) {
            if (r.where.fileidx < 0 || r.where.fileidx >= (int)files.size() || r.where.line <= 0) continue;
            if (!any) {
                j.Key("relatedInformation");
                j.BeginArray();
                any = true;
            }
            j.BeginObject();
            j.Key("location");
            j.BeginObject();
            j.Member("uri", files[(size_t)r.where.fileidx].uri);
            WriteRangeOf(j, r.where, files[(size_t)r.where.fileidx].text);
            j.EndObject();
            j.Member("message", r.message);
            j.EndObject();
        }
        if (any) j.EndArray();
        j.EndObject();
        p.json = std::move(j.s);
        return p;
    }

    // A file's diagnostics, as every root reaching it last gave them: what
    // they report alike once, and an empty list, so the editor drops the
    // ones before, where they give none or no root reaches the file.
    void PublishDiagnostics(const string &uri) {
        JsonOut j;
        j.BeginObject();
        j.Member("jsonrpc", "2.0");
        j.Member("method", "textDocument/publishDiagnostics");
        j.Key("params");
        j.BeginObject();
        j.Member("uri", uri);
        j.Key("diagnostics");
        j.BeginArray();
        set<string_view> seen;
        for (auto &r : roots)
            if (auto it = r->published.find(uri); it != r->published.end())
                for (auto &d : it->second)
                    if (seen.insert(d.Key()).second) j.Raw(d.json);
        j.EndArray();
        j.EndObject();
        j.EndObject();
        rpc.Send(j.s);
    }

    // The attempt's diagnostics replace those of the root's last attempt,
    // and every file either of them reached is published again.
    // Diagnostics, like locations, go under the URI the server spells for
    // a file (UriOfPath), whatever spelling the editor opened it by. A
    // diagnostic at no place in the program (a file that cannot be opened)
    // is reported at the root file's first line.
    void Publish(Root &r, const Analysis &an) {
        auto &ast = *an.ast;
        map<int, vector<const Diagnostic *>> perfile;
        vector<const Diagnostic *> nowhere;
        for (auto &d : an.diags) {
            if (d.where.fileidx >= 0 && d.where.fileidx < (int)ast.sources.size() && d.where.line > 0)
                perfile[d.where.fileidx].push_back(&d);
            else nowhere.push_back(&d);
        }
        map<string, vector<PublishedDiagnostic>> published;
        for (size_t i = 0; i < ast.sources.size(); i++) {
            auto &diags = published[an.files[i].uri];
            for (auto d : perfile[(int)i]) diags.push_back(RenderDiagnostic(*d, an, (int)i));
            if (i == 0) for (auto d : nowhere) diags.push_back(RenderDiagnostic(*d, an, 0));
        }
        if (ast.sources.empty() && !nowhere.empty()) {
            // The root itself could not be read: its message, at its first line.
            auto &diags = published[UriOfPath(r.path)];
            for (auto d : nowhere) {
                JsonOut j;
                j.BeginObject();
                j.Key("range");
                j.Raw("{\"start\":{\"line\":0,\"character\":0},\"end\":{\"line\":0,\"character\":0}}");
                j.Member("severity", (int64_t)(d->warning ? 2 : 1));
                j.Member("source", "goose");
                j.Member("message", d->message);
                j.EndObject();
                diags.push_back({ j.s, j.s.size() });
            }
        }
        swap(r.published, published);
        for (auto &[uri, diags] : r.published) PublishDiagnostics(uri);
        for (auto &[uri, diags] : published) if (!r.published.count(uri)) PublishDiagnostics(uri);
    }
};

}  // namespace goose
