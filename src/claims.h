// The report `goose check --claims` prints: what the compiler knows of each
// function that its source does not say. Which checks are proven and which
// stay in the program, and why; what may abort in it and in what it calls;
// its clauses, waits and effects; the arrays it may change the length of;
// and which of its loops have independent iterations (LoopDeps).
//
// A function here is a declaration, not a specialization. The bounds-check
// pass (BCE) judges every copy of a body, one per specialization and one per
// place it was inlined; all of them are merged by where their nodes are in
// the source, so that a check is proven where every copy of it is.

namespace goose {

struct Claims {
    Ast &ast;
    BCE &bce;

    struct Check {
        const char *kind;
        Line at;
        string text;
        bool proven = true;       // In every copy.
        set<string> whys;         // For those where it is not.
        string hint;              // What would prove it, where that is known.
        bool entry = false;       // Of its function's own clause, not of a call.
    };
    struct Loop {
        Line at;
        string text;              // Its head.
        bool independent = true;
        set<string> whys;
    };
    struct Fn {
        SFunction *sf;
        map<tuple<int, int, int, int, int, string_view>, Check> checks;   // By file, extent and kind.
        map<tuple<int, int, int>, Loop> loops;
        set<string> aborts;       // The kinds of check kept in its own text.
        // Those a caller can abort by. A `requires` clause is the caller's to
        // meet, so one checked at entry is not among them: the calls that do
        // not establish it are the callers' own checks.
        set<string> passes;
        set<string> below;        // And in that of the functions its copies reach.
        bool waits = false, waitsbelow = false;   // An untimed qget here or in what it runs.
        bool compiled = false;    // Some copy of it is in the program.
        // A bounds check is kept in it, in a function it reaches or in a
        // block handed to it, which `checkfree` answers for as well.
        bool boundsbelow = false;
        int effects = 0;
        set<string> grows, resizes;
        bool anyarray = false;    // May change arrays the analysis cannot name.
        // Every call of it is inlined, and it may change arrays that the
        // analysis cannot name in the code as written (Inlined).
        bool unsummarized = false;
        // Of those arrays, the ones in variables outside it, and the ones
        // its own text shrinks or resizes, or only grows, by a builtin.
        set<string> outer, textresizes, textgrows;
        vector<FnSpec *> specs;
    };
    map<SFunction *, Fn> fns;
    Fn globals {};            // The checks in the initializers of the program's globals.
    unordered_map<int, vector<SFunction *>> spans;   // Function bodies by file.
    map<tuple<int, int, int>, set<string>> kept;     // Checks kept in blocks, by source position.

    // `abortsites`: where the C generated for a release build may abort
    // (CodeGen::LocArgs), which finds what no node here is known to check.
    Claims(Ast &ast, BCE &bce, const vector<AbortSite> &abortsites)
        : ast(ast), bce(bce) {
        for (auto sf : ast.functions)
            if (sf->body && !sf->coro && !sf->iscororesult) spans[sf->line.fileidx].push_back(sf);
        for (auto sp : ast.fnspecs) {
            auto f = Of(sp->sf);
            if (!f) continue;
            f->specs.push_back(sp);
            f->effects |= sp->effects;
            if (!sp->live || !sp->body) continue;
            f->compiled = true;
            Lengths(*f, sp, bce.effects);
            Walk(sp->body, sp->sf);
        }
        for (auto &[sf, f] : fns) Inlined(f);
        ast.ForEachRootTree([&](Node *n) { Walk(n, nullptr); });
        for (auto &l : bce.loops) {
            auto f = At(l.f->line, l.sp ? l.sp->sf : nullptr);
            if (!f) continue;
            auto &e = f->loops[{ l.f->line.fileidx, l.f->line.line, l.f->line.col }];
            e.at = l.f->line;
            auto &file = *ast.sources[e.at.fileidx].second;
            auto from = Offset(e.at.fileidx, e.at.line, std::max(e.at.col, 1));
            auto to = std::max(from, Offset(e.at.fileidx, l.f->body->line.line, std::max(l.f->body->line.col, 1)));
            e.text = OneLine(string_view(file).substr(from, to - from));
            if (l.why.empty()) continue;
            e.independent = false;
            e.whys.insert(l.why);
        }
        for (auto &v : bce.siteverdicts) Called(v);
        for (auto &s : abortsites) {
            if (!s.line.line) continue;
            // A field default lies outside the function using it. Keep the
            // enclosing body for checks with no function at their source position.
            auto within = s.in.back() ? s.in.back()->sf : nullptr;
            auto f = At(s.line, ast.InlineOwner(s.line, within));
            if (!f) continue;
            if (s.kind == AB_WAIT) {
                f->waits = true;
                if (!s.in.front() && f != &globals) globals.waitsbelow = true;
                kept[{ s.line.fileidx, s.line.line, s.line.col }].insert(AB_WAIT);
            } else Other(*f, s.line, s.kind);
        }
        auto aborts = [&](Fn &f) {
            for (auto &[at, c] : f.checks) if (!c.proven) {
                f.aborts.insert(c.kind);
                if (c.entry) continue;
                f.passes.insert(c.kind);
                kept[{ c.at.fileidx, c.at.line, c.at.col }].insert(c.kind);
            }
        };
        for (auto &[sf, f] : fns) {
            for (auto &name : f.resizes) f.grows.erase(name);
            aborts(f);
        }
        aborts(globals);
        for (auto &[sf, f] : fns) Reach(f);
        Reach(globals);
    }

    // The kinds `checkfree` refuses.
    static bool Bounds(string_view kind) {
        return kind == AB_INDEX || kind == AB_SLICE || kind == AB_CONVERSION || kind == AB_REQUIRES;
    }

    Fn *Of(SFunction *sf) {
        if (!sf || !sf->body || sf->iscororesult) return nullptr;
        if (sf->coro) sf = sf->coro;
        auto &f = fns[sf];
        f.sf = sf;
        return &f;
    }

    // The function whose text line l is in: an inlined copy keeps its own
    // lines, and a block passed to a function those of whoever wrote it.
    Fn *At(Line l, SFunction *within) {
        auto it = spans.find(l.fileidx);
        auto sf = it == spans.end() ? nullptr : BCE::InnermostSpan(it->second, l);
        if (!sf) sf = ast.InlineOwner(l, within);
        if (!sf) return l.line && Ours(l.fileidx) ? &globals : nullptr;
        return Of(sf);
    }

    // Whether what a file holds is reported: the standard library's is not,
    // unless the program is itself one of its files.
    bool Ours(int fileidx) const { return ast.StdlibFile(0) || !ast.StdlibFile(fileidx); }

    // What the functions called from f's specializations keep, directly or
    // not. By specialization, since a function that takes a block calls
    // something else in each.
    void Reach(Fn &f) {
        set<FnSpec *> seen;
        for (auto todo = f.specs; !todo.empty();) {
            auto sp = todo.back();
            todo.pop_back();
            if (!seen.insert(sp).second) continue;
            for (auto c : sp->callees) todo.push_back(c);
            auto g = Of(sp->sf);
            if (!g || g == &f) continue;
            f.below.insert(g->passes.begin(), g->passes.end());
            f.waitsbelow = f.waitsbelow || g->waits;
        }
        // A block's checks belong to its writer, but each function that
        // runs it can abort there too. The block may call another block
        // from its lexical environment, outside the first block's span.
        for (auto sp : seen)
            for (auto block : sp->blocks) {
                auto l = block->line, e = block->end;
                if (At(l, nullptr) == &f) continue;
                auto it = kept.lower_bound({ l.fileidx, l.line, l.col });
                for (; it != kept.end() && it->first < tuple { e.fileidx, e.line, e.col }; ++it)
                    for (auto &kind : it->second) {
                        if (kind == AB_WAIT) f.waitsbelow = true;
                        else f.below.insert(kind);
                    }
            }
        for (auto &k : f.aborts) f.boundsbelow = f.boundsbelow || Bounds(k);
        for (auto &k : f.below) f.boundsbelow = f.boundsbelow || Bounds(k);
    }

    // ------------------------------------------------------------------
    // One body.

    void Walk(Node *n, SFunction *within) {
        if (!n) return;
        if (auto ix = Is<Index>(n)) {
            if (Checked(ix)) Note(n, within, AB_INDEX, ix->nobc);
        } else if (auto se = Is<SliceExpr>(n)) {
            Note(n, within, AB_SLICE, se->nobc);
        } else if (auto ac = Is<AsCast>(n)) {
            if (IsIndexT(ac->totype)) Note(n, within, AB_CONVERSION, ac->nobc);
        } else if (auto bn = Is<Binary>(n)) {
            Divides(n, within, bn->op, bn->right, bn->safediv);
        } else if (auto a = Is<Assign>(n)) {
            Divides(n, within, a->op, a->rhs, a->safediv);
            if (auto t = a->lval->exprtype; t && t->kind == TY_ARRAY) Touches(a->lval, within, false);
        } else if (auto ib = Is<InlineBlock>(n)) {
            // A global initializer has no specialization to hold its callees.
            if (!within && ib->spec) globals.specs.push_back(ib->spec);
            // Codegen records result's check at the call. Only its argument
            // is user code in this copy of the helper.
            if (ib->sf->iscororesult) {
                for (auto st : ib->body->stmts) if (BCE::InlineArg(st)) Walk(st, within);
                return;
            }
            within = ib->sf;
        } else if (auto c = Is<Call>(n)) {
            if (!within) {
                if (c->spec && c->builtin < 0) globals.specs.push_back(c->spec);
                for (auto d : c->dispatch) globals.specs.push_back(d);
                for (auto [type, sp] : c->fmtspecs) globals.specs.push_back(sp);
            }
            Aborts(c, within);
        }
        RunChildren(n, [&](Node *ch) { Walk(ch, within); });
    }

    // An index of a compile-time constant that its array's size settles is
    // no check at all (BCE::JudgeIndex counts neither).
    static bool Checked(Index *ix) { return ix->nobc || !Is<IntLit>(ix->idx) || !IndexInRangeByType(ix); }

    void Divides(Node *n, SFunction *within, TType op, Node *by, bool proven) {
        if (op != T_DIV && op != T_MOD && op != T_DIVEQ && op != T_MODEQ) return;
        auto t = by->exprtype;
        if (!t || t->kind != TY_INT) return;
        if (auto lit = Is<IntLit>(by); lit && lit->val && lit->val != -1) return;
        if (auto id = Is<Ident>(by); id && (id->genericint ? *id->genericint : id->vdef && id->vdef->constlit))
            return;
        Note(n, within, AB_DIVISION, proven);
    }

    void Aborts(Call *c, SFunction *within) {
        // An implicit call's clause is listed on the formatter. The print
        // and its callers can abort there too.
        for (auto &[type, sp] : c->fmtspecs) {
            auto it = bce.clauses.find(sp);
            if (it == bce.clauses.end()) continue;
            for (auto check : it->second.checks) {
                if (check->nobc) continue;
                if (auto f = At(c->line, within)) {
                    f->below.insert(AB_REQUIRES);
                    f->passes.insert(AB_REQUIRES);
                    kept[{ c->line.fileidx, c->line.line, c->line.col }].insert(AB_REQUIRES);
                }
                break;
            }
        }
        auto recv = c->ArgNodes().empty() ? nullptr : c->ArgNodes()[0];
        switch (c->builtin) {
            case B_ABORT:  Note(c, within, AB_ABORT, c->nobc); break;
            case B_ASSERT:
                if (c->req) Required(c, within);
                else Note(c, within, AB_ASSERT, c->nobc);
                break;
            case B_PUSH: case B_APPEND:
                Touches(recv, within, true);
                // Any other array grows until its data stack is full.
                if (recv && BCE::IsLimited(recv)) Note(c, within, AB_CAPACITY, c->nobc);
                break;
            case B_RESIZE: Note(c, within, AB_RESIZE, c->nobc); Touches(recv, within, false); break;
            case B_POP:    Note(c, within, AB_POP, c->nobc); Touches(recv, within, false); break;
            case B_POP_N:  Note(c, within, AB_POPN, c->nobc); Touches(recv, within, false); break;
            case B_CLEAR:  Touches(recv, within, false); break;
            // Where these are not proven, codegen's sites say so (Other).
            case B_FREE:      if (c->nobc) Note(c, within, AB_INDEX, true); break;
            case B_MOVE_FROM: if (c->nobc) Note(c, within, AB_LENGTH, true); break;
            case B_CHUNK:     if (c->nobc) Note(c, within, AB_CHUNK, true); break;
            case B_QLIMIT:    if (c->nobc) Note(c, within, AB_THREAD, true); break;
            default:          break;
        }
    }

    // The length of `array` changes in the text of a function.
    void Touches(Node *array, SFunction *within, bool grows) {
        while (array) {
            if (auto d = Is<Dot>(array)) array = d->obj;
            else if (auto ix = Is<Index>(array)) array = ix->obj;
            else break;
        }
        auto id = array ? Is<Ident>(array) : nullptr;
        if (!id) return;
        if (auto f = At(id->line, within)) (grows ? f->textgrows : f->textresizes).insert(string(id->name));
    }

    // One conjunct of a clause at one call of its function, which is a check
    // of the function that makes the call.
    void Called(const BCE::SiteVerdict &v) {
        auto f = At(v.call, v.caller);
        if (!f) return;
        auto at = v.req->cond->line;
        auto &c = f->checks[{ v.call.fileidx, v.call.line, v.call.col, -at.line, at.col, AB_REQUIRES }];
        c.kind = AB_REQUIRES;
        c.at = v.call;
        c.text = cat(v.req->sf->qname, " requires ", RequirementText(*v.req));
        if (v.ok) return;
        c.proven = false;
        c.whys.insert(v.here.empty() ? "not established here" : cat("not established: ", v.here));
    }

    // One at the head of its function's body, which stays there for the calls
    // that do not establish it. Those report it, but for the ones that no
    // call in the program stands for.
    void Required(Call *c, SFunction *within) {
        if (c->nobc) return;
        if (bce.explain && (c->req->call.line || !bce.OpenEntry(c))) return;
        Note(c, within, AB_REQUIRES, false);
        auto f = At(c->line, within);
        if (!f) return;
        for (auto &[at, k] : f->checks) {
            if (k.kind != AB_REQUIRES || k.at.line != c->line.line || k.at.col != c->line.col) continue;
            // Without call-site verdicts the caller inherits the entry check.
            k.entry = bce.explain;
            k.text = cat("requires ", RequirementText(*c->req));
            k.whys = { bce.explain ? "kept for calls this report does not list: at startup, from C, of a thread's "
                                     "entry point, or a print's of a format overload"
                                   : "--no-bce keeps every check" };
        }
    }

    void Note(Node *n, SFunction *within, const char *kind, bool proven) {
        auto f = At(n->line, within);
        if (!f) return;
        auto &c = f->checks[{ n->line.fileidx, n->line.line, n->line.col, n->end.line, n->end.col, kind }];
        c.kind = kind;
        c.at = n->line;
        // A copy whose operands were substituted has less of the text.
        if (auto text = SourceText(n); text.size() > c.text.size()) c.text = text;
        if (proven) return;
        c.proven = false;
        if (Bounds(kind) && !bce.explain) {
            c.whys.insert("--no-bce keeps all bounds checks");
            return;
        }
        if (auto it = bce.whys.find(n); it != bce.whys.end()) c.whys.insert(it->second);
        if (auto ix = Is<Index>(n); ix && c.hint.empty()) c.hint = Hint(ix);
    }

    // An index stored in a field or an element carries no fact, but a type can:
    // one that names the array (§3.11), which only a global can be, or a field
    // of one. A program that hands the struct of its arrays to every function
    // has the types once that struct is a global.
    string Hint(Index *ix) {
        auto t = ix->obj->exprtype;
        if (t && t->kind == TY_REF) t = t->ref->sub;
        if (!t || t->kind != TY_ARRAY || t->arr->akind != A_GROW || Is<IntLit>(ix->idx)) return "";
        auto root = ix->obj;
        while (auto d = Is<Dot>(root)) root = d->obj;
        auto id = Is<Ident>(root);
        if (!id || !id->vdef) return "";
        auto array = bce.ExprText(ix->obj);
        // It has the type: what is left is that working it out may grow the
        // array, whose length an Index reads before it does.
        auto it = ix->idx->exprtype;
        if (IsIndexT(it) && it->ix->arr && !it->ix->upto && it->ix->arr->name == array)
            return "the length is read before the index is worked out: name the index in a "
                   "`let` ahead of it";
        if (id->vdef->isglobal) return cat("an index of type `u32 in ", array, "` needs no check");
        if (root == ix->obj || !id->vdef->type || id->vdef->type->kind != TY_REF ||
            IsIndexT(it)) return "";
        return cat("were `", id->name, "` a global, or the same one at every call, an index of "
                   "type `u32 in ", array, "` would need no check");
    }

    // A check codegen emitted at l, unless the node there was judged. A
    // judged check may be proven where the C still tests.
    void Other(Fn &f, Line l, const char *kind) {
        for (auto &[at, c] : f.checks)
            if (c.at.fileidx == l.fileidx && c.at.line == l.line && c.at.col == l.col &&
                string_view(c.kind) == kind) return;
        auto &c = f.checks[{ l.fileidx, l.line, l.col, 0, 0, kind }];
        c.kind = kind;
        c.at = l;
        c.proven = false;
        auto from = Offset(l.fileidx, l.line, 1), to = Offset(l.fileidx, l.line + 1, 1);
        c.text = OneLine(string_view(*ast.sources[l.fileidx].second).substr(from, to - from));
    }

    // Where a line and column are in the text of a file.
    unordered_map<int, vector<size_t>> linestarts;
    size_t Offset(int fileidx, int line, int col) {
        auto &text = *ast.sources[fileidx].second;
        auto &starts = linestarts[fileidx];
        if (starts.empty()) {
            starts.push_back(0);
            for (size_t i = 0; i < text.size(); i++) if (text[i] == '\n') starts.push_back(i + 1);
        }
        if (line > (int)starts.size()) return text.size();
        return std::min(starts[line - 1] + col - 1, text.size());
    }

    static string OneLine(string_view text) {
        string s;
        for (auto ch : text) {
            if (ch == '\n' || ch == '\r' || ch == '\t') ch = ' ';
            if (ch != ' ' || (!s.empty() && s.back() != ' ')) s += ch;
        }
        while (!s.empty() && (s.back() == ' ' || s.back() == ';')) s.pop_back();
        return s;
    }

    // As the text report shows it, cut where it is long but not in a character.
    static string Short(const string &s) {
        if (s.size() <= 60) return s;
        auto n = (size_t)57;
        while (n && ((uint8_t)s[n] & 0xC0) == 0x80) n--;
        return s.substr(0, n) + "...";
    }

    // The node as written, on one line.
    string SourceText(Node *n) {
        auto l = n->line, e = n->end;
        l.col = LocOf(n).col;
        if (l.fileidx >= 0 && l.fileidx < (int)ast.sources.size() && l.col > 0 && e.col > 0) {
            string_view text = *ast.sources[l.fileidx].second;
            auto from = Offset(l.fileidx, l.line, l.col), to = Offset(l.fileidx, e.line, e.col);
            // A node that starts with a parenthesized operand is at the operand.
            auto open = 0, need = 0;
            for (auto i = from; i < to; i++) {
                open += (text[i] == '(') - (text[i] == ')');
                need = std::max(need, -open);
            }
            for (; need && from && (text[from - 1] == '(' || text[from - 1] == ' '); from--)
                need -= text[from - 1] == '(';
            if (to > from) return OneLine(text.substr(from, to - from));
        }
        return OneLine(bce.ExprText(n));
    }

    // The arrays reachable through its parameters, and in variables outside
    // it, whose length running this body may change (BCE::Effects).
    void Lengths(Fn &f, FnSpec *sp, const map<FnSpec *, BCE::Effects> &effects) {
        auto it = effects.find(sp);
        if (it == effects.end()) return;
        auto &e = it->second;
        auto names = [&](const set<int> &ps, const set<VarDef *> &vs, set<string> &to) {
            for (auto i : ps)
                if (i < (int)f.sf->params.size()) to.insert(string(f.sf->params[i].name));
            for (auto v : vs) {
                to.insert(string(v->name));
                f.outer.insert(string(v->name));
            }
        };
        names(e.params, e.vars, f.resizes);
        names(e.grown, e.grownvars, f.grows);
        f.anyarray = f.anyarray || e.opaque;
    }

    // For a function inlined everywhere, no optimized body is left to say it.
    // The code as written names the same arrays, but more often has others
    // that it cannot name. Those are not `anyarray`, or inlining a function
    // would look like a new effect of it.
    void Inlined(Fn &f) {
        if (f.compiled) return;
        for (auto sp : f.specs) Lengths(f, sp, bce.written);
        f.unsummarized = f.anyarray;
        f.anyarray = false;
    }

    // ------------------------------------------------------------------
    // Printing. Only the program's own functions are listed, unless the
    // program is itself a file of the standard library.

    vector<const Fn *> Listed() {
        vector<const Fn *> v;
        for (auto &[sf, f] : fns) if (Ours(sf->line.fileidx)) v.push_back(&f);
        std::sort(v.begin(), v.end(), [&](const Fn *a, const Fn *b) {
            auto key = [](const Fn *f) {
                return tuple { f->sf->line.fileidx, f->sf->line.line, f->sf->line.col };
            };
            return key(a) < key(b);
        });
        return v;
    }

    static vector<string> Declared(const SFunction *sf) {
        vector<string> v;
        if (sf->checkfree) v.push_back(sf->abortfree ? "abortfree" : "checkfree");
        if (sf->isinline) v.push_back("inline");
        if (sf->issimd) v.push_back("simd");
        if (sf->isrec) v.push_back("recursive");
        if (sf->trusted) v.push_back("trusted");
        for (auto &p : sf->params) if (p.isdistinct) v.push_back(cat("distinct ", p.name));
        return v;
    }

    // The declaration's own syntax survives specialization and inlining.
    // Results are in scope only in an ensures clause. A requires clause
    // can use the same spelling for a global.
    static string Clause(SFunction *sf, Node *cond, bool normalize = false) {
        if (!cond) return {};
        Requirement r { sf, cond };
        if (!normalize) return RequirementText(r);
        return RequirementText(r, nullptr, [&](string_view name) {
            for (size_t i = 0; i < sf->params.size(); i++)
                if (sf->params[i].name == name) return cat("$p", i);
            if (cond == sf->promise)
                for (size_t i = 0; i < sf->retnames.size(); i++)
                    if (sf->retnames[i].name == name) return cat("$r", i);
            for (size_t i = 0; i < sf->generics.size(); i++)
                if (sf->generics[i].integer && sf->generics[i].name == name) return cat("$g", i);
            return string(name);
        });
    }

    // The parameters as declared, and the type parameters: with the function
    // around it, what tells the functions of one name apart.
    static vector<string> Params(const SFunction *sf) {
        vector<string> v;
        for (auto &p : sf->params) {
            v.push_back(string(p.name));
            if (!p.type) continue;
            v.back() += ": ";
            p.type->Dump(v.back());
        }
        return v;
    }
    static vector<string> TypeParams(const SFunction *sf) {
        vector<string> v;
        for (auto &g : sf->generics) v.push_back(string(g.name));
        return v;
    }
    static string Around(const SFunction *sf) { return sf->outer ? string(sf->outer->qname) : string(); }

    // `checkfree` holds where no copy of the function, or of one it reaches,
    // keeps a bounds check; it is worth saying where there is one to keep.
    static bool HoldsCheckfree(const Fn &f) {
        if (f.sf->checkfree || f.boundsbelow) return false;
        for (auto &[at, c] : f.checks)
            if (Bounds(c.kind)) return true;
        return false;
    }

    static bool MayWait(const Fn &f) { return f.waits || f.waitsbelow; }

    // The same of `abortfree`, where anything in it could have aborted.
    static bool HoldsAbortfree(const Fn &f) {
        return !f.sf->abortfree && !f.checks.empty() && f.aborts.empty() && f.below.empty() && !MayWait(f);
    }

    static vector<string> EffectNames(int e) {
        vector<string> v;
        if (e & E_IO) v.push_back("prints");
        if (e & E_QUEUE) v.push_back("uses thread queues");
        if (e & E_THREAD) v.push_back("spawns or awaits threads");
        if (e & E_EXIT) v.push_back("exits");
        if (e & E_EXTERN) v.push_back("calls C code");
        return v;
    }

    template<typename C> static string Join(const C &c, const char *sep = ", ") {
        string s;
        for (auto &x : c) {
            if (!s.empty()) s += sep;
            s += x;
        }
        return s;
    }

    struct Totals {
        int fns = 0, noabort = 0, checkfree = 0, abortfree = 0, loops = 0, independent = 0;
        map<string, pair<int, int>> checks;   // Kind -> proven, of how many.
    };
    static void Count(const Fn &f, map<string, pair<int, int>> &counts) {
        for (auto &[at, c] : f.checks) {
            auto &e = counts[c.kind];
            e.first += c.proven;
            e.second++;
        }
    }
    Totals Sum(const vector<const Fn *> &listed) const {
        Totals t;
        Count(globals, t.checks);
        for (auto f : listed) {
            t.fns++;
            t.noabort += f->aborts.empty() && f->below.empty();
            t.checkfree += HoldsCheckfree(*f);
            t.abortfree += HoldsAbortfree(*f);
            Count(*f, t.checks);
            for (auto &[at, l] : f->loops) {
                t.loops++;
                t.independent += l.independent;
            }
        }
        return t;
    }

    // Whether the line of a check needs its file named: a field's default is
    // checked where a literal leaves it out, and globals are in any file.
    static bool Elsewhere(const Fn &f, const Check &c) {
        return !f.sf || c.at.fileidx != f.sf->line.fileidx;
    }

    // A check that stays, and what it would take to prove it.
    void Kept(string &s, const Fn &f, const Check &c, string_view note = "") {
        Append(s, "    ", Elsewhere(f, c) ? cat(ast.sources[c.at.fileidx].first, ":") : string(),
               c.at.line, ": ", Short(c.text), note, "\n");
        for (auto &w : c.whys) Append(s, "        ", w, "\n");
        if (!c.hint.empty()) Append(s, "        hint: ", c.hint, "\n");
    }

    void Head(string &s, const Fn &f) {
        Append(s, "fn ", f.sf->qname, "  ", ast.sources[f.sf->line.fileidx].first, ":", f.sf->line.line);
    }

    // The checks of f: how many are proven, and those that stay.
    void Checks(string &s, const Fn &f) {
        map<string, pair<int, int>> counts;
        Count(f, counts);
        vector<string> v;
        for (auto &[k, n] : counts) v.push_back(cat(k, " ", n.first, " of ", n.second));
        if (!v.empty()) Append(s, "  proven    ", Join(v), "\n");
        for (auto &[at, c] : f.checks) if (!c.proven) Kept(s, f, c);
    }

    static void Waits(string &s, const Fn &f) {
        if (!MayWait(f)) return;
        Append(s, "  may wait without end at qget",
               !f.waitsbelow ? "" : f.waits ? " here and in what it calls" : " in what it calls", "\n");
    }

    string Text() {
        string s;
        auto listed = Listed();
        for (auto f : listed) {
            Head(s, *f);
            if (auto d = Declared(f->sf); !d.empty()) Append(s, "  ", Join(d));
            s += "\n";
            if (f->sf->clause) Append(s, "  requires  ", Clause(f->sf, f->sf->clause), "\n");
            if (f->sf->promise) Append(s, "  ensures   ", Clause(f->sf, f->sf->promise), "\n");
            Checks(s, *f);
            s += "  may abort ";
            if (f->aborts.empty() && f->below.empty()) s += "no";
            else {
                s += f->aborts.empty() ? "" : Join(f->aborts);
                if (!f->below.empty())
                    Append(s, f->aborts.empty() ? "" : "; ", "in what it calls: ", Join(f->below));
            }
            s += "\n";
            Waits(s, *f);
            if (auto e = EffectNames(f->effects); !e.empty())
                Append(s, "  effects   ", Join(e), "\n");
            vector<string> arrays;
            if (f->anyarray) arrays.push_back("may resize arrays the analysis cannot name");
            if (!f->resizes.empty()) arrays.push_back(cat("may resize ", Join(f->resizes)));
            if (!f->grows.empty()) arrays.push_back(cat("only grows ", Join(f->grows)));
            if (!bce.explain)
                arrays.push_back("not summarized: --no-bce");
            else if (f->unsummarized)
                arrays.push_back(cat(arrays.empty() ? "" : "others ", "not summarized: every call of it is inlined"));
            if (!arrays.empty()) Append(s, "  arrays    ", Join(arrays, "; "), "\n");
            for (auto &[at, l] : f->loops)
                Append(s, "  loop      ", l.at.line, ": ",
                       l.independent ? string("independent") : Join(l.whys, "; or "), "\n");
            if (HoldsAbortfree(*f)) s += "  would hold: abortfree\n";
            else if (HoldsCheckfree(*f)) s += "  would hold: checkfree\n";
            s += "\n";
        }
        if (!globals.checks.empty() || MayWait(globals)) {
            s += "global initializers\n";
            Checks(s, globals);
            Waits(s, globals);
            s += "\n";
        }
        auto t = Sum(listed);
        Append(s, t.fns, " functions: ", t.noabort, " cannot abort, ", t.checkfree,
               " could be declared checkfree, ", t.abortfree, " abortfree\n");
        for (auto &[k, n] : t.checks) Append(s, "  ", k, ": ", n.first, " of ", n.second, " proven\n");
        if (t.loops) Append(s, "  loops: ", t.independent, " of ", t.loops, " independent\n");
        return s;
    }

    // What decides which checks are proven, beside the program.
    string Options(int optlevel) const { return cat("-O", optlevel, bce.explain ? "" : " --no-bce"); }

    string JsonText(int optlevel) {
        string s = "{\n\"options\": \"" + Options(optlevel) + "\",\n\"functions\": [";
        auto quoted = [&](const auto &c) {
            s += "[";
            auto first = true;
            for (auto &x : c) {
                if (!first) s += ", ";
                first = false;
                JsonQuote(s, x);
            }
            s += "]";
        };
        auto clause = [&](SFunction *sf, Node *cond) {
            if (!cond) {
                s += "null";
                return;
            }
            s += "{\"text\": ";
            JsonQuote(s, Clause(sf, cond));
            s += ", \"normalized\": ";
            JsonQuote(s, Clause(sf, cond, true));
            s += "}";
        };
        auto checks = [&](const Fn &f) {
            s += "\"checks\": [";
            auto csep = "";
            for (auto &[at, c] : f.checks) {
                Append(s, csep, "{\"kind\": \"", c.kind, "\", \"line\": ", c.at.line, ", \"col\": ",
                       c.at.col, ", \"text\": ");
                csep = ", ";
                JsonQuote(s, c.text);
                if (Elsewhere(f, c)) {
                    s += ", \"file\": ";
                    JsonQuote(s, ast.sources[c.at.fileidx].first);
                }
                Append(s, ", \"proven\": ", c.proven ? "true" : "false");
                if (!c.whys.empty()) {
                    s += ", \"why\": ";
                    quoted(c.whys);
                }
                if (!c.hint.empty()) {
                    s += ", \"hint\": ";
                    JsonQuote(s, c.hint);
                }
                s += "}";
            }
            Append(s, "], \"waits\": ", f.waits ? "true" : "false",
                   ", \"waitsInCalls\": ", f.waitsbelow ? "true" : "false");
        };
        auto listed = Listed();
        auto sep = "\n";
        for (auto f : listed) {
            Append(s, sep, "{\"name\": ");
            sep = ",\n";
            JsonQuote(s, f->sf->qname);
            if (f->sf->outer) {
                s += ", \"in\": ";
                JsonQuote(s, Around(f->sf));
            }
            s += ", \"typeParams\": ";
            quoted(TypeParams(f->sf));
            s += ", \"params\": ";
            quoted(Params(f->sf));
            s += ", \"file\": ";
            JsonQuote(s, ast.sources[f->sf->line.fileidx].first);
            Append(s, ", \"line\": ", f->sf->line.line, ", \"claims\": ");
            quoted(Declared(f->sf));
            s += ", \"requires\": ";
            clause(f->sf, f->sf->clause);
            s += ", \"ensures\": ";
            clause(f->sf, f->sf->promise);
            s += ", ";
            checks(*f);
            s += ", \"aborts\": ";
            quoted(f->aborts);
            s += ", \"abortsInCalls\": ";
            quoted(f->below);
            s += ", \"effects\": ";
            quoted(EffectNames(f->effects));
            s += ", \"resizes\": ";
            quoted(f->resizes);
            s += ", \"grows\": ";
            quoted(f->grows);
            Append(s, ", \"resizesUnknown\": ",
                   !bce.explain || f->anyarray || f->unsummarized ? "true" : "false",
                   ", \"loops\": [");
            auto csep = "";
            for (auto &[at, l] : f->loops) {
                Append(s, csep, "{\"line\": ", l.at.line, ", \"text\": ");
                JsonQuote(s, l.text);
                Append(s, ", \"independent\": ", l.independent ? "true" : "false");
                csep = ", ";
                if (!l.whys.empty()) {
                    s += ", \"why\": ";
                    quoted(l.whys);
                }
                s += "}";
            }
            s += "], \"wouldHold\": ";
            vector<string> holds;
            if (HoldsCheckfree(*f)) holds.push_back("checkfree");
            if (HoldsAbortfree(*f)) holds.push_back("abortfree");
            quoted(holds);
            s += "}";
        }
        auto t = Sum(listed);
        s += "\n],\n\"globals\": {";
        checks(globals);
        Append(s, "},\n\"totals\": {\"functions\": ", t.fns, ", \"cannotAbort\": ", t.noabort,
               ", \"couldBeCheckfree\": ", t.checkfree,
               ", \"couldBeAbortfree\": ", t.abortfree, ", \"loops\": ", t.loops,
               ", \"independentLoops\": ", t.independent, ", \"checks\": {");
        auto csep = "";
        for (auto &[k, n] : t.checks) {
            Append(s, csep, "\"", k, "\": {\"proven\": ", n.first, ", \"total\": ", n.second, "}");
            csep = ", ";
        }
        return s + "}}\n}\n";
    }
};

}  // namespace goose
