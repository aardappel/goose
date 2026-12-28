// What `goose check --claims-since` prints: what an earlier report of
// `--claims-json` knew of a program and the one on it now does not (Claims),
// and which clauses of the functions in both have changed.
//
// An edit moves lines, renames things and rewrites text, so nothing is
// matched by where it is. Functions are matched by name and signature, and
// within one the checks of a kind, and the loops, by their text; what is
// left on both sides is matched in order, so that a check that stays under
// another name for its index is the one that stayed.
//
// What a function may do that it could not is told where it comes in: of
// the function whose own text does it, or calls something that did it all
// along. Those that have it from a call or a block they run are named in a
// list at the end, which leaves none out.

namespace goose {

struct ClaimsSince {
    using Fn = Claims::Fn;

    Claims &now;
    const Json &before;
    string options;                       // Those of the report on it now.
    vector<const Fn *> listed;
    map<const Fn *, const Json *> was;    // The functions of both reports.

    ClaimsSince(Claims &now, const Json &before, int optlevel)
        : now(now), before(before), options(now.Options(optlevel)), listed(now.Listed()) {
        Match();
        for (auto f : listed) if (was.count(f)) Gain(*f, *was[f]);
    }

    static vector<string> Strings(const Json &f, const char *key) {
        vector<string> s;
        for (auto &j : f.Arr(key)) s.push_back(j.str);
        return s;
    }
    static bool True(const Json &f, const char *key) {
        auto j = f.Get(key);
        return j && j->b;
    }
    template<typename C> static bool Has(const C &c, const string &x) {
        return std::find(c.begin(), c.end(), x) != c.end();
    }

    static vector<string> ParamTypes(vector<string> params) {
        for (auto &p : params) p.erase(0, p.find(':'));
        return params;
    }

    void Match() {
        map<string, vector<const Json *>> named;
        for (auto &f : before.Arr("functions")) named[f.Str("name")].push_back(&f);
        // Prefer an exact signature, then allow parameter renames, then
        // compare arity, enclosing function and finally just the name.
        for (auto closeness = 4; closeness >= 0; closeness--)
            for (auto f : listed) {
                if (was.count(f)) continue;
                auto &olds = named[string(f->sf->qname)];
                auto it = std::find_if(olds.begin(), olds.end(), [&](const Json *o) {
                    if (closeness && o->Str("in") != Claims::Around(f->sf)) return false;
                    if (closeness > 1 && o->Arr("params").size() != f->sf->params.size()) return false;
                    if (closeness < 3) return true;
                    if (Strings(*o, "typeParams") != Claims::TypeParams(f->sf)) return false;
                    if (closeness == 3)
                        return ParamTypes(Strings(*o, "params")) == ParamTypes(Claims::Params(f->sf));
                    return Strings(*o, "params") == Claims::Params(f->sf);
                });
                if (it == olds.end()) continue;
                was[f] = *it;
                olds.erase(it);
            }
        for (auto &[name, olds] : named) for (auto o : olds) gone.push_back(o);
    }
    vector<const Json *> gone;            // Those of the earlier report alone.

    // ------------------------------------------------------------------
    // What a function may do now that it could not.

    static constexpr const char *ABORTS = "may abort", *WAITS = "may wait without end",
                                *RESIZES = "may resize ", *GROWS = "grows ",
                                *UNNAMED = "may resize arrays the analysis cannot name";
    map<const Fn *, set<string>> gained;
    set<const Fn *> uncompared;           // Not as to their arrays (Gain).

    static bool MayAbort(const Fn &f) { return !f.aborts.empty() || !f.below.empty(); }
    static bool MayAbort(const Json &o) {
        return !o.Arr("aborts").empty() || !o.Arr("abortsInCalls").empty();
    }
    static bool NewWait(const Fn &f, const Json &o) {
        return Claims::MayWait(f) && o.Get("waits") && !True(o, "waits") && !True(o, "waitsInCalls");
    }

    static string_view ParamName(const Json &p) {
        return string_view(p.str).substr(0, p.str.find(':'));
    }
    static bool Parameter(const Json &o, const string &name) {
        for (auto &p : o.Arr("params")) if (ParamName(p) == name) return true;
        return false;
    }

    // The name the earlier report has for a parameter: that at its place.
    static string NameBefore(const Fn &f, const Json &o, const string &name) {
        auto &ps = o.Arr("params");
        if (ps.size() != f.sf->params.size()) return name;
        for (size_t i = 0; i < ps.size(); i++)
            if (f.sf->params[i].name == name) return string(ParamName(ps[i]));
        return name;
    }

    void Gain(const Fn &f, const Json &o) {
        auto &to = gained[&f];
        if (MayAbort(f) && !MayAbort(o)) to.insert(ABORTS);
        if (NewWait(f, o)) to.insert(WAITS);
        auto had = Strings(o, "effects");
        for (auto &e : Claims::EffectNames(f.effects)) if (!Has(had, e)) to.insert(e);
        if (!now.bce.explain || before.Str("options").find("--no-bce") != string::npos) return;
        auto unnamed = True(o, "resizesUnknown");
        if (f.anyarray && !unnamed) to.insert(UNNAMED);
        // Where only the earlier report has arrays it could not name, one
        // that is named now may have been among them.
        if (unnamed && !f.anyarray && !f.unsummarized) {
            uncompared.insert(&f);
            return;
        }
        auto resized = Strings(o, "resizes"), grown = Strings(o, "grows");
        // A parameter follows its position. A change of global or captured
        // name can redirect a write even if only one name changed.
        auto then = [&](const string &x) {
            if (f.outer.count(x)) return Parameter(o, x) ? string() : x;
            auto name = NameBefore(f, o, x);
            return Parameter(o, name) ? name : string();
        };
        for (auto &x : f.resizes)
            if (!Has(resized, then(x))) to.insert(cat(RESIZES, x));
        for (auto &x : f.grows)
            if (auto name = then(x); !Has(resized, name) && !Has(grown, name)) to.insert(cat(GROWS, x));
    }

    // Whether f does `what`, for the kinds of gain above.
    static bool Does(const Fn &f, const string &what) {
        if (what == ABORTS) return MayAbort(f);
        if (what == WAITS) return Claims::MayWait(f);
        if (what == UNNAMED) return f.anyarray;
        if (what.rfind(RESIZES, 0) == 0) return f.resizes.count(what.substr(strlen(RESIZES))) != 0;
        if (what.rfind(GROWS, 0) == 0) {
            auto x = what.substr(strlen(GROWS));
            return f.grows.count(x) || f.resizes.count(x);
        }
        return Has(Claims::EffectNames(f.effects), what);
    }

    // And whether the text of a function does, apart from its calls.
    bool TextDoes(SFunction *sf, const string &what) {
        auto f = now.Of(sf);
        if (what == ABORTS) return f && !f->passes.empty();
        if (what == WAITS) return f && f->waits;
        if (what == UNNAMED) return false;
        if (what.rfind(RESIZES, 0) == 0) return f && f->textresizes.count(what.substr(strlen(RESIZES)));
        if (what.rfind(GROWS, 0) == 0) return f && f->textgrows.count(what.substr(strlen(GROWS)));
        return Has(Claims::EffectNames(sf->texteffects), what);
    }

    // Whether what f gained comes in with f. Calls are followed through the
    // functions that no comparison is made of: new ones and the library's,
    // and for an array also those that no complete one is made of.
    bool ComesIn(const Fn &f, const string &what) {
        if (what == ABORTS && !f.aborts.empty()) return true;
        if (TextDoes(f.sf, what)) return true;
        // Which array a parameter stands for is each function's own affair.
        auto arrays = false;
        for (auto kind : { RESIZES, GROWS })
            if (what.rfind(kind, 0) == 0) {
                if (!f.outer.count(what.substr(strlen(kind)))) return true;
                arrays = true;
            }
        auto elsewhere = false;
        for (auto sp : f.specs) elsewhere = elsewhere || !sp->blocks.empty();
        // By specialization, as in Claims::Reach.
        set<FnSpec *> seen(f.sf->textcalls);
        for (vector<FnSpec *> todo(seen.begin(), seen.end()); !todo.empty();) {
            auto sp = todo.back();
            todo.pop_back();
            auto sf = sp->sf->coro ? sp->sf->coro : sp->sf;
            if (sf == f.sf) continue;
            auto fn = now.Of(sf);
            if (fn && was.count(fn)) {
                auto gains = gained[fn].count(what) != 0, does = Does(*fn, what);
                elsewhere = elsewhere || gains;
                // Of one with arrays it cannot name, the summary may leave
                // out what its callees do.
                auto open = arrays && (does ? uncompared.count(fn) != 0 : fn->anyarray || fn->unsummarized);
                if (does && !gains && !open) return true;
                if (gains || !open) continue;
            }
            if (TextDoes(sf, what)) return true;
            elsewhere = elsewhere || !sp->blocks.empty();
            for (auto c : sp->callees) if (seen.insert(c).second) todo.push_back(c);
        }
        return !elsewhere;
    }

    // ------------------------------------------------------------------
    // What no longer holds.

    template<typename T> struct Then { string text; bool held = false; const T *now = nullptr; bool holds = false; };

    // Pairs the items of now, in order, with those of before. `news` is
    // called with each that no longer holds, and whether its very text did.
    // Returns how many failed then and no longer do.
    template<typename T, typename News>
    static int Worse(const vector<Then<T>> &before, const vector<Then<T>> &items, News news) {
        map<string, pair<vector<bool>, vector<const Then<T> *>>> texts;
        for (auto &b : before) texts[b.text].first.push_back(b.held);
        for (auto &i : items) texts[i.text].second.push_back(&i);
        auto better = 0, failed = 0;      // Of `failed`, the text is gone.
        map<const T *, bool> worse;       // The value: whether its text held.
        for (auto &[text, sides] : texts) {
            auto &[held, is] = sides;
            if (held.size() == is.size()) {
                // As many as there were: each is the one at its place.
                for (size_t k = 0; k < is.size(); k++) {
                    if (held[k] && !is[k]->holds) worse[is[k]->now] = true;
                    better += !held[k] && is[k]->holds;
                }
                continue;
            }
            auto heldn = (int)std::count(held.begin(), held.end(), true), failn = (int)held.size() - heldn;
            for (auto i : is) heldn -= i->holds && heldn;
            for (auto i : is) {
                if (i->holds) continue;
                if (failn) failn--;
                else worse[i->now] = heldn-- > 0;
            }
            failed += failn;
        }
        for (auto &i : items) {
            auto it = worse.find(i.now);
            if (it == worse.end()) continue;
            if (it->second || !failed) news(*i.now, it->second);
            else failed--;
        }
        return better + failed;
    }

    int stay = 0, fewer = 0;              // More checks that stay, and fewer.

    // The checks of f that stay now and did not in o.
    void Checks(string &s, const Fn &f, const Json &o) {
        // By kind, so that a check only ever stands for one of its own.
        map<string, pair<vector<Then<Claims::Check>>, vector<Then<Claims::Check>>>> kinds;
        for (auto &c : o.Arr("checks"))
            kinds[c.Str("kind")].first.push_back({ c.Str("text"), True(c, "proven") });
        for (auto &[at, c] : f.checks) kinds[c.kind].second.push_back({ c.text, false, &c, c.proven });
        for (auto &[kind, sides] : kinds) {
            string of;
            fewer += Worse(sides.first, sides.second, [&](const Claims::Check &c, bool held) {
                now.Kept(of, f, c, held ? "  (was proven)" : "");
                stay++;
            });
            if (!of.empty()) Append(s, "  now stays ", kind, "\n", of);
        }
    }

    int dependent = 0;

    void Loops(string &s, const Fn &f, const Json &o) {
        vector<Then<Claims::Loop>> then, items;
        auto fewerloops = 0;
        for (auto &l : o.Arr("loops")) {
            then.push_back({ l.Str("text"), True(l, "independent") });
            fewerloops += then.back().held;
        }
        for (auto &[at, l] : f.loops) {
            items.push_back({ l.text, false, &l, l.independent });
            fewerloops -= l.independent;
        }
        Worse(then, items, [&](const Claims::Loop &l, bool held) {
            // A new loop, or one of a new text where as many are independent
            // as before, lost nothing.
            if (!held && fewerloops <= 0) return;
            fewerloops--;
            dependent++;
            Append(s, "  loop      ", l.at.line, ": no longer independent: ", Claims::Join(l.whys, "; or "), "\n");
        });
    }

    static void Declared(string &s, const Fn &f, const Json &o) {
        auto claims = Strings(o, "claims");
        set<string> same;                 // `distinct` by the names it had then.
        for (auto &p : f.sf->params)
            if (p.isdistinct) same.insert(cat("distinct ", NameBefore(f, o, string(p.name))));
        vector<string> dropped;
        for (auto &c : claims)
            if (c == "checkfree"   ? !f.sf->checkfree
                : c == "abortfree" ? !f.sf->abortfree
                                   : c.rfind("distinct ", 0) == 0 && !same.count(c))
                dropped.push_back(c);
        if (!dropped.empty()) Append(s, "  claims    no longer ", Claims::Join(dropped), "\n");
        if (f.sf->trusted && !Has(claims, "trusted")) s += "  claims    now trusted\n";

        // A different clause need not be a weaker one. Compare the syntax
        // with its bindings, even where the same name changed position.
        auto clause = [&](const char *key, Node *cond) {
            auto old = o.Get(key);
            if (!old) return;  // Earlier reports did not record clauses.
            auto was = old->Str("normalized"), now = Claims::Clause(f.sf, cond, true);
            if (was == now) return;
            auto prev = old->Str("text"), next = Claims::Clause(f.sf, cond);
            Append(s, "  ", key, string(10 - strlen(key), ' '));
            if (was.empty()) Append(s, "added ", next, "\n");
            else if (now.empty()) Append(s, "removed ", prev, "\n");
            else if (prev == next) Append(s, "bindings changed from ", was, " to ", now, "\n");
            else Append(s, "changed from ", prev, " to ", next, "\n");
        };
        clause("requires", f.sf->clause);
        clause("ensures", f.sf->promise);
    }

    string Text() {
        string s;
        if (auto o = before.Str("options"); o != options)
            Append(s, "note: the earlier report was made with ", o, " and this one with ", options,
                   ", which prove different checks\n\n");
        if (auto globals = before.Get("globals"); !globals || !globals->Get("waits"))
            s += "note: the earlier report did not record clauses or waits without end, so these are not compared\n\n";
        // A name in the list at the end, with its line where it is not alone.
        map<string_view, int> names;
        for (auto f : listed) names[f->sf->qname]++;
        map<string, vector<string>> through;
        auto lost = false;
        auto entry = [&](const string &body, auto head) {
            if (body.empty()) return;
            lost = true;
            head();
            Append(s, "\n", body, "\n");
        };
        static const Json none;
        auto aborting = 0, safer = 0;
        for (auto f : listed) {
            auto it = was.find(f);
            auto &o = it == was.end() ? none : *it->second;
            string body;
            Checks(body, *f, o);
            aborting += MayAbort(*f) && !MayAbort(o);
            safer += !MayAbort(*f) && MayAbort(o);
            if (it != was.end()) {
                vector<string> effects, arrays;
                for (auto &what : gained[f]) {
                    if (!ComesIn(*f, what)) {
                        auto q = string(f->sf->qname);
                        through[what].push_back(names[f->sf->qname] > 1 ? cat(q, ":", f->sf->line.line) : q);
                    } else if (what == ABORTS) {
                        Append(body, "  may abort ", f->aborts.empty() ? "in what it calls: " : "",
                               Claims::Join(f->aborts.empty() ? f->below : f->aborts), ", and could not before\n");
                    } else if (what == WAITS) {
                        Claims::Waits(body, *f);
                    } else if (what == UNNAMED || what.rfind(RESIZES, 0) == 0 || what.rfind(GROWS, 0) == 0) {
                        arrays.push_back(what);
                    } else {
                        effects.push_back(what);
                    }
                }
                if (!effects.empty()) Append(body, "  effects   now ", Claims::Join(effects), "\n");
                if (!arrays.empty()) Append(body, "  arrays    now ", Claims::Join(arrays), "\n");
                Loops(body, *f, o);
                Declared(body, *f, o);
            } else if (f->waits) Claims::Waits(body, *f);
            entry(body, [&] {
                now.Head(s, *f);
                if (it == was.end()) s += "  new";
            });
        }
        for (auto o : gone) {
            for (auto &c : o->Arr("checks")) fewer += !True(c, "proven");
            safer += MayAbort(*o);
        }
        string body;
        auto globals = before.Get("globals");
        Checks(body, now.globals, globals ? *globals : none);
        if (globals && NewWait(now.globals, *globals)) Claims::Waits(body, now.globals);
        entry(body, [&] { s += "global initializers"; });
        if (!through.empty()) {
            lost = true;
            s += "by what they call or the blocks they run, now\n";
            for (auto &[what, fns] : through) Append(s, "  ", what, ": ", Claims::Join(fns), "\n");
            s += "\n";
        }
        if (!lost) s += "nothing lost\n";
        Append(s, "checks that stay: +", stay, " -", fewer, "; functions that may abort: +", aborting,
               " -", safer, "; loops no longer independent: ", dependent, "\n");
        return s;
    }
};

// Reads what `--claims-json` printed. A shell may have written it to its
// file with a byte order mark, or as UTF-16 (`>` in Windows PowerShell).
inline Json LoadClaims(const string &path) {
    string text;
    if (!LoadFile(path, text)) throw CompileError { cat("cannot read the earlier report: ", path) };
    if (text.compare(0, 2, "\xFF\xFE") == 0) {
        string utf8;
        for (size_t i = 2; i + 1 < text.size(); i += 2) {
            auto unit = [&](size_t at) { return (uint8_t)text[at] | (unsigned)(uint8_t)text[at + 1] << 8; };
            auto c = unit(i);
            if (c >= 0xD800 && c < 0xDC00 && i + 3 < text.size()) {
                c = 0x10000 + ((c - 0xD800) << 10) + (unit(i + 2) - 0xDC00);
                i += 2;
            }
            JsonReader::Utf8(utf8, c);
        }
        text = std::move(utf8);
    } else if (text.compare(0, 3, "\xEF\xBB\xBF") == 0) {
        text.erase(0, 3);
    }
    Json j;
    try {
        j = ParseJson(text);
    } catch (CompileError &) {}
    // A report without the options is one of an older compiler, which has
    // too little to compare with.
    auto functions = j.Get("functions");
    if (!functions || functions->kind != Json::ARRAY || j.Str("options").empty())
        throw CompileError { cat("not a report that --claims-json of this version made: ", path) };
    return j;
}

}  // namespace goose
