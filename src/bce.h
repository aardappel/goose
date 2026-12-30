// Goose compiler — bounds-check elimination. Runs between the optimizer and
// codegen over every live specialization body (plus global initializers), and
// marks Index / SliceExpr nodes whose runtime check provably cannot fire
// (Index::nobc / SliceExpr::nobc), and pops of an array known to be
// non-empty (Call::nobc); codegen then omits those checks. The pass
// never changes semantics: an elided check is one that could not have aborted.
//
// The analysis is a flow-sensitive difference-constraint domain over four
// base kinds: the constant zero, integer variables, array lengths
// (len(place)), and one-shot bases for expressions the operation itself
// bounds, with facts of the form `l <= r + c`. Queries are shortest paths
// over the fact graph (Bellman-Ford with saturating weights), extended by
// always-true axioms: sub-64-bit integer storage ranges, `0 <= len <= 2^48`
// (an array length is bounded by the address space), and the invariants
// inferred below.
//
// Value pinning. Every base carries a generation; a base (v, g) denotes the
// value the variable/length held while generation g was current at that
// program point, so a kill merely opens a new generation and existing facts
// stay true about the pinned old value — which is exactly what makes the
// snapshot bounds of `for i in n` loops sound across iterations. Length
// mutations additionally add a bridging fact between the generations when
// their direction is known (grow: old <= new, shrink: new <= old), so facts
// survive pure growth — indexing a grow-only array stays provable across
// pushes — and are cut by shrinks. Monotone variables (all writes are
// guarded, non-wrapping increments, or all decrements, plain assignments
// included where each is proven to move the same way) get the same bridges
// across their kill points.
//
// Facts come from: `for` headers (0 <= i < n at the appropriate snapshot),
// while/if/assert conditions and their negations (through !/&&/||; a side
// `i + c` counts where the facts show it did not wrap), integer match arms,
// declaration and assignment equalities with recognizable right-hand sides,
// ++/--/+=/-= which shift facts in place when the pre-state provably cannot
// wrap at the variable's width, and completed checks: past `a[i]` the
// program only continues with 0 <= i < len. A `!=` is strict against a side
// the facts already order (`len != 0` is `len >= 1`). Condition facts are suppressed
// when evaluating the condition itself may have changed tracked state (a
// mutating call inside it), since the comparison then ran against pre-kill
// values.
//
// Lengths are tracked exactly where the program states them: a literal's
// element count, `resize`/`clear`, a push or a constant-length append as a
// delta on the previous length, a counted loop whose body pushes a fixed
// number of times per iteration, and a slice binding, whose length is the
// difference of its bounds (`src[lo..lo + W]` is W long, so the row-slice
// idiom needs no assert). Values likewise: `a % b` and `a & b` land in
// [0, b], a nonnegative `a / d` or `a >> k` in [0, a] (d >= 0, or any
// count), with the dividend's constant bounds divided or shifted by a
// constant, and a cast whose value the facts already place in the target's
// range carries its operand's term across — together these prove the
// reduce-a-hash-into-a-table idiom without any guard in the source.
//
// Products and two-variable sums fall outside a difference domain, so they
// are handled by intervals instead: where both operands have constant bounds,
// `a * b` takes the extremes of the four corner products and `a ± b` the sum
// of the two ranges, on a one-shot base. That is what proves a row-major
// index — `y * W + x` against a `W * H` length — and the interval is only
// stated when it fits the expression's own width, since §6.2 arithmetic wraps
// there in release builds. A sum whose one operand varies within a small
// range is also related to the other operand: `i * 4 + b` for b in 0..3 lies
// within three of `i * 4`.
//
// A multiple of a term by a constant (`x * m`, `x << k`) and a floor
// quotient of one (`x >> k`, a nonnegative `x / m`) are Lin bases, which
// remember their operand: two with the same m relate as their operands do,
// scaled (`2 * i <= 2 * n - 2` from `i < n`) or divided and rounded up
// (`j >> 5 <= ((n + 31) >> 5) - 1` from `j < n`), and the same multiple of
// one base is one base, so `4 * i` and `4 * i + 4` bound a slice four long.
// A completed check or a length that bounds a quotient bounds its operand in
// turn (QuotBack): `resize((n + 31) >> 5)` puts n below 2^53.
//
// Aliasing uses the checker's reference provenance (VarDef::ref.root chains):
// a write or grow/shrink kills the length bases of every place it may name.
// Storage is unreachable to a callee, and to unknown references, unless its
// owner is a global, is captured, or has its address taken (creating any
// reference into a variable's storage requires one of those); reference
// parameters use the specialization's root classes, where distinct classes
// are provably distinct roots and none names storage of a variable the body
// declares. Unknown callees kill everything reachable.
//
// Calls into user code are summarized rather than assumed hostile. A first
// pass computes, per specialization, the storage its body may resize or
// overwrite beyond its own locals -- by parameter index for what it reaches
// through a reference parameter, by variable for globals and captured outer
// locals -- and the integers it may write, as a fixpoint over the call
// graph (a callee's effects, translated to the arguments, are its caller's).
// A call then kills exactly the places those effects can name, so a length
// fact survives a call to a kernel that only reads and writes elements. In
// the other direction, every call site records what it proves about the
// arguments -- constant bounds on a passed array's length, and how the
// passed lengths and integers relate -- and a specialization whose every
// site has been analyzed enters with the meet of those facts about its
// parameters: `blur(&a, &b)` from a caller that knows both lengths makes
// `src.len == W * W` a fact inside `blur`. Specializations are analyzed
// callers first for that; a site inside a recursive cycle is not analyzed
// yet when its callee is, and such a callee simply gets nothing.
//
// Loops: a body is first walked in a kills-only mode to invalidate whatever
// any earlier iteration may have changed, then walked for real; while-loop
// condition facts re-establish at every body entry. Invariants (v >= 0,
// v <= len(P) + c, and wrap-freedom for the bridges above) are inferred by a
// recording pass that checks every write of an eligible variable preserves
// them, then granted as axioms to the judging pass — this is what proves the
// classic `var i = 0; while i < a.len { ... a[i] ...; i++; }` and the
// post-loop `a[start..i]` slice. The declaration picks c: 0, or what a start
// above the length needs (`var j = 1` before `while j + 4 <= a.len`), and
// also -1 where the start is below it, as a masked probe index stays.
// Growth alone never breaks `v <= len(P) + c`, so
// only a shrink disqualifies P. Globals get the same treatment across the
// whole program (RunAll's first phase), which is what a cursor kept in a
// global needs: its upper bound comes from the loop condition, its lower
// bound from nothing else. A counter that a counted `for` loop's body steps
// by at most one per iteration keeps the distance to the loop index it had
// on entry, which bounds a partition's or compaction's second index by the
// first (StepCounters). After the loop it, like an array the body pushes at
// most one element onto (PushesOf), is within the iterations of where it was.
//
// `requires` and `ensures` clauses: a call is judged against its callee's
// `requires`, and states its `ensures`, about its results and the lengths
// the callee left. The `ensures` is proven at every return by a walk of the
// code as written, ahead of the optimizer (RefuteAll), which also finds what
// can only fail.
//
// Speculation: in the body of a loop that can be straight-line code, codegen
// evaluates the right operand of && or || whatever the left gives where that
// cannot fail or have an effect (CodeGen::Speculatable), which lets the C
// compiler if-convert and vectorize the loop. An index there qualifies only
// if its check holds without the facts the left operand establishes, so the
// judging pass probes each such right operand once more from the state after
// the left, with neither the left's facts nor those of any && or || nested
// in it (Binary::specidx, ProbeRight).
#pragma once

namespace goose {

// Whether index ix is in bounds by the types alone: a fixed array indexed by
// a constant within it, or by an integer whose type holds no value outside it
// (a u8 into a [256]). Codegen speculates such an index whatever this pass
// proved about it (CodeGen::Speculatable).
inline bool IndexInRangeByType(Index *ix) {
    auto at = ix->obj->exprtype;
    if (at && IsPlainRef(at)) at = at->ref->sub;
    if (!at || !IsArrayKind(at, A_FIXED) || at->arr->size <= 0) return false;
    auto n = at->arr->size;
    if (auto lit = Is<IntLit>(ix->idx)) return !lit->uns && lit->val >= 0 && lit->val < n;
    auto it = ix->idx->exprtype;
    if (!it || !IsIntT(it)) return false;
    auto [lo, hi] = IntRange(it->intstorage);
    return lo >= 0 && hi < n;
}

struct BCE {
    Ast &ast;

    // Reporting: totals plus per-source-line outcomes for --bce-test.
    int idxelided = 0, idxtotal = 0, slelided = 0, sltotal = 0;
    map<pair<int, int>, pair<int, int>> lineout;   // (file, line) -> (elided, kept).
    // The same for the other checks an operation makes (JudgeAbort).
    int abelided = 0, abtotal = 0;
    map<pair<int, int>, pair<int, int>> abortout;

    // checkfree (spec §7.14): no bounds check runs while a
    // checkfree function does. A check belongs to the text it was written in,
    // as for --bce-test, so a checkfree function's own text, nested functions
    // and blocks included, is judged in every specialization, every inlined
    // copy and whatever the optimizer restated a check as. What it calls is
    // judged where it runs inside one:
    // the standalone body of each specialization that code inside one calls
    // (`verified`, each with the chain of calls to it from a checkfree one),
    // and a copy inlined into such code, but not one inlined elsewhere. Every
    // check kept is recorded with why, once per line and reason.
    //
    // abortfree is the same claim about everything that can abort. It is a
    // checkfree function to this pass, which refuses its bounds checks; the
    // rest are refused by what codegen writes (RefuseAborts).
    struct Claim {
        bool SFunction::*declared;
        vector<SFunction *> spans = {};
        map<FnSpec *, vector<FnSpec *>> verified = {};
    };
    Claim checkfree { &SFunction::checkfree }, abortfree { &SFunction::abortfree };
    FnSpec *judging = nullptr;       // Whose body the judging walk is in; null for a global's.
    vector<InlineBlock *> inlined;   // The inlined bodies the walk is in, outermost first.
    vector<SFunction *> fnspans;     // All function bodies, for naming a check's writer.
    struct KeptCheck {
        Line line;
        string why, msg;
        vector<Diagnostic::Related> related = {};
        const Node *node = nullptr;   // To underline, where the error is of all of it.
    };
    vector<KeptCheck> claimfails;

    // Declarations may share a line. Of the ones enclosing the check, the
    // innermost starts last. The parser's end is one past the closing brace.
    static SFunction *InnermostSpan(const vector<SFunction *> &spans, Line l) {
        auto pos = [](Line p) { return pair { p.line, p.col }; };
        SFunction *in = nullptr;
        for (auto sf : spans) {
            if (sf->line.fileidx != l.fileidx || l.line < sf->line.line || l.line > sf->end.line)
                continue;
            if (l.col && (pos(l) < pos(sf->line) || pos(l) >= pos(sf->end))) continue;
            if (!in || pos(in->line) < pos(sf->line)) in = sf;
        }
        return in;
    }

    SFunction *WriterOf(Line l) {
        if (fnspans.empty())
            for (auto sf : ast.functions) if (sf->body) fnspans.push_back(sf);
        return InnermostSpan(fnspans, l);
    }

    void ClaimSpans(Claim &claim) {
        for (auto sf : ast.functions)
            if (sf->*claim.declared && sf->body) claim.spans.push_back(sf);
    }

    static string Claiming(const SFunction *sf) {
        return cat(sf->abortfree ? "abortfree fn " : "checkfree fn ", sf->qname);
    }

    // Whether any code of an abortfree function is in the program, which is
    // what RefuseAborts needs the C of.
    bool ClaimsNoAbort() const {
        for (auto sf : abortfree.spans) if (!sf->specs.empty()) return true;
        return false;
    }

    // Code in body in[0] (null for a global's), inside the bodies inlined
    // into it down to in.back(): the chain of calls from a claiming function
    // to it, or empty where it does not run inside one. A standalone body
    // runs where it is called from, an inlined copy where it was inlined to,
    // and a claiming function's own body inside itself.
    vector<FnSpec *> ChainOf(const Claim &claim, const vector<FnSpec *> &in) {
        vector<FnSpec *> chain;
        size_t k = 0;
        auto &verified = claim.verified;
        if (auto it = in[0] ? verified.find(in[0]) : verified.end(); it != verified.end()) {
            chain = it->second;
        } else {
            for (k = 1; k < in.size() && !(in[k] && in[k]->sf->*claim.declared); k++) {}
            if (k == in.size()) return chain;
            chain.push_back(in[k]);
        }
        for (auto i = k + 1; i < in.size(); i++) if (in[i]) chain.push_back(in[i]);
        return chain;
    }

    // Adds to `verified` what code under n calls where that code runs inside
    // a claiming function: a call's callee, a dispatch's cases and the
    // format overloads a print reaches. A thread spawned does not run inside
    // its spawner.
    void ScanVerified(Claim &claim, Node *n, vector<FnSpec *> &in, vector<FnSpec *> &todo) {
        if (!n) return;
        if (auto ib = Is<InlineBlock>(n)) {
            for (auto st : ib->body->stmts)
                if (auto vd = InlineArg(st)) for (auto i : vd->inits) ScanVerified(claim, i, in, todo);
            in.push_back(ib->spec);
            for (auto st : ib->body->stmts) if (!InlineArg(st)) ScanVerified(claim, st, in, todo);
            ScanVerified(claim, ib->body->tail, in, todo);
            in.pop_back();
            return;
        }
        if (auto c = Is<Call>(n)) {
            auto reach = [&](FnSpec *sp) {
                if (!sp->live || !sp->body || claim.verified.count(sp)) return;
                auto chain = ChainOf(claim, in);
                if (chain.empty()) return;
                chain.push_back(sp);
                claim.verified[sp] = std::move(chain);
                todo.push_back(sp);
            };
            if (c->spec && c->builtin < 0) reach(c->spec);
            for (auto d : c->dispatch) reach(d);
            for (auto &fs : c->fmtspecs) reach(fs.second);
        }
        RunChildren(n, [&](Node *ch) { ScanVerified(claim, ch, in, todo); });
    }

    // A parameter binding at the top of an inlined body: its argument is the
    // caller's code, and runs where the caller does.
    static VarDecl *InlineArg(Node *st) {
        auto vd = Is<VarDecl>(st);
        return vd && vd->inline_arg ? vd : nullptr;
    }

    // Whether the walk is in vd's inits as an argument of the innermost
    // inlined body.
    bool InInlineArg(VarDecl *vd) {
        if (!vd->inline_arg || inlined.empty()) return false;
        for (auto st : inlined.back()->body->stmts) if (st == vd) return true;
        return false;
    }

    void VerifiedSpecs(Claim &claim) {
        if (claim.spans.empty()) return;
        vector<FnSpec *> todo, in;
        for (auto sp : ast.fnspecs)
            if (sp->live && sp->body && sp->sf->*claim.declared) {
                claim.verified[sp] = { sp };
                todo.push_back(sp);
            }
        // Calls from a claiming function's copies inlined elsewhere, then
        // from each body verified, as it is found.
        for (auto sp : ast.fnspecs)
            if (sp->live && sp->body && !claim.verified.count(sp)) {
                in = { sp };
                ScanVerified(claim, sp->body, in, todo);
            }
        ast.ForEachRootTree([&](Node *n) {
            in = { nullptr };
            ScanVerified(claim, n, in, todo);
        });
        for (size_t i = 0; i < todo.size(); i++) {
            in = { todo[i] };
            ScanVerified(claim, todo[i]->body, in, todo);
        }
    }

    BCE(Ast &_ast) : ast(_ast) {
        // Program startup enters main independently of any calls in Goose.
        if (auto sf = ast.MainFunction(); sf && !sf->specs.empty()) opaquesites.insert(sf->specs[0]);
    }

    // ------------------------------------------------------------------
    // Bases, facts, terms.

    enum BaseKind : uint8_t { BK_ZERO, BK_VAR, BK_LEN, BK_TMP };

    struct Base {
        uint8_t kind = BK_ZERO;
        int id = 0;
        int gen = 0;
        bool operator==(const Base &o) const {
            return kind == o.kind && id == o.id && gen == o.gen;
        }
    };

    struct Fact { Base l, r; int64_t c; };   // l <= r + c.
    struct Exclusion { Base l, r; int64_t c; };   // l != r + c.
    struct Term { bool ok = false; Base b; int64_t off = 0; };

    // A one-shot base that is an exact multiple of a term, tmp == x * m, or
    // a floor quotient of one, tmp == floor(x / m), m >= 1. Two of these
    // with the same m relate as their operands do (LinRelate), which is what
    // compares `2 * i + 1` with a `2 * n` length or `j >> 5` with a
    // `(n + 31) >> 5` one. A quotient is `exact` once x's term is known to
    // be the value the machine divided rather than one that wrapped. One made
    // for a condition's operand (`cond`) predates what the condition and the
    // guards after it show about x, so a later use states that (Restate).
    struct Lin { int tmp; Term x; int64_t m; bool quot, exact, cond = false; };

    // The generation of each variable or place id a kill has bumped, by id;
    // the others are at 0. A body bumps few, and a flow is copied at every
    // branch, so they are a sorted list rather than a hash table.
    struct Gens {
        struct Gen { int id, gen; };
        small_vector<Gen, 8> gens;

        // Where id is, or would go.
        size_t At(int id) const {
            auto it = std::lower_bound(gens.begin(), gens.end(), id,
                                       [](const Gen &g, int i) { return g.id < i; });
            return (size_t)(it - gens.begin());
        }
        int Get(int id) const {
            auto i = At(id);
            return i < gens.size() && gens[i].id == id ? gens[i].gen : 0;
        }
        void Set(int id, int gen) {
            auto i = At(id);
            if (i < gens.size() && gens[i].id == id) gens[i].gen = gen;
            else gens.insert(gens.begin() + i, { id, gen });
        }
        // Per id, the later of the two.
        static Gens Max(const Gens &a, const Gens &b) {
            Gens r;
            size_t i = 0, j = 0;
            while (i < a.gens.size() || j < b.gens.size()) {
                auto ai = i < a.gens.size() ? a.gens[i].id : INT32_MAX;
                auto bj = j < b.gens.size() ? b.gens[j].id : INT32_MAX;
                if (ai < bj) r.gens.push_back(a.gens[i++]);
                else if (bj < ai) r.gens.push_back(b.gens[j++]);
                else r.gens.push_back({ ai, std::max(a.gens[i++].gen, b.gens[j++].gen) });
            }
            return r;
        }
    };
    // The Lin bases a flow has made, with their operands named as that flow
    // names them: a shift reinterprets a variable's base in place
    // (ShiftCore), so the operands move with the facts, path by path.
    struct Flow {
        vector<Fact> facts;
        small_vector<Exclusion, 2> excluded;
        bool Excludes(Base l, Base r, int64_t c) const {
            for (auto &e : excluded)
                if ((e.l == l && e.r == r && e.c == c) ||
                    (e.l == r && e.r == l && -e.c == c)) return true;
            return false;
        }
        Gens vgen, pgen;   // By var id / place id.
        small_vector<Lin, 4> lins;
        // Sorted var ids whose current value a write has placed against a
        // re-bindable place's length since its last rebind (LeLenHolds).
        small_vector<int, 4> lestated;
        bool dead = false;      // The code here never runs (Never).
        // Names this state of the above, for the graph kept of it (BuildGraph):
        // whatever changes them calls Changed. 0: of no graph.
        int ver = 0;
    };
    Flow flow;
    int flowseq = 0;
    void Changed() { flow.ver = ++flowseq; }
    int nextgen = 0;

    static constexpr int64_t INF = INT64_MAX;
    // §10.4: a data stack reserves at most 2^48 bytes, so no value is larger
    // and no array longer than that. Guaranteed rather than assumed, and the
    // 15 bits of headroom below i64 are what make size arithmetic (i + 1,
    // len - 1, len + len) provably free of overflow.
    static constexpr int64_t LENMAX = MAX_VALUE_SIZE;
    static constexpr int64_t OFFCAP = int64_t(1) << 32;
    static constexpr int64_t CCAP = int64_t(1) << 60;
    static constexpr size_t MAXFACTS = 200;

    // Saturating adds: INF is an absorbing "unprovable" sentinel, positive
    // overflow saturates to it (weakens, never strengthens, a <= bound), and
    // the negative side clamps finitely.
    static int64_t SatAdd(int64_t a, int64_t b) {
        if (a == INF || b == INF) return INF;
        if (b > 0 && a > INF - 1 - b) return INF;
        if (b < 0 && a < INT64_MIN - b) return -CCAP;
        auto r = a + b;
        return r < -CCAP ? -CCAP : r;
    }
    static int64_t SatSub(int64_t a, int64_t b) {
        if (b == INT64_MIN) return a >= 0 ? INF : (a + INT64_MAX) + 1;
        return SatAdd(a, -b);
    }
    static bool SmallOff(int64_t c) { return c > -OFFCAP && c < OFFCAP; }

    // Variable interning (Base holds compact ids).
    unordered_map<const VarDef *, int> varid;
    vector<VarDef *> varof;
    int VarId(VarDef *v) {
        auto it = varid.find(v);
        if (it != varid.end()) return it->second;
        auto id = (int)varof.size();
        varid[v] = id;
        varof.push_back(v);
        return id;
    }
    static Base Zero() { return Base { BK_ZERO, 0, 0 }; }
    // An anonymous base for one evaluation of an expression whose value range
    // the operation itself bounds (§6.2 modulo and mask). A fresh base per
    // evaluation, so a later evaluation of the same node never inherits the
    // earlier one's facts.
    int nexttmp = 0;
    Base TmpBase() { return Base { BK_TMP, nexttmp++, 0 }; }
    // Constant bounds a one-shot base carries by construction, kept as
    // axioms of that base rather than as facts: they hold wherever the base
    // can be named, and they never compete for the fact cap.
    unordered_map<int, pair<int64_t, int64_t>> tmpival;
    Base VarBase(VarDef *v) {
        auto id = VarId(v);
        return Base { BK_VAR, id, flow.vgen.Get(id) };
    }
    Base LenBase(int pid) { return Base { BK_LEN, pid, flow.pgen.Get(pid) }; }

    void AddFactB(Base l, Base r, int64_t c) {
        if (l == r) return;
        while (flow.Excludes(l, r, c)) c--;
        if (c >= CCAP) return;              // Too weak to matter.
        if (c < -CCAP) c = -CCAP;
        // A bound that a one-shot base's own interval gives is an axiom
        // already (DistsFrom), and would only take a place under the cap.
        if (l.kind == BK_ZERO && r.kind == BK_TMP) {
            auto it = tmpival.find(r.id);
            if (it != tmpival.end() && SatSub(0, it->second.first) <= c) return;
        } else if (r.kind == BK_ZERO && l.kind == BK_TMP) {
            auto it = tmpival.find(l.id);
            if (it != tmpival.end() && it->second.second <= c) return;
        }
        for (auto &f : flow.facts)
            if (f.l == l && f.r == r) {
                if (c < f.c) { f.c = c; Changed(); }   // Keep the strongest.
                return;
            }
        if (flow.facts.size() >= MAXFACTS) flow.facts.erase(flow.facts.begin());
        flow.facts.push_back({ l, r, c });
        Changed();
    }

    // ------------------------------------------------------------------
    // Places: an array/slice location nameable as a variable plus a chain of
    // struct fields, with reference crossings marked (-1 path entries). The
    // "ultimate" storage owner drives aliasing.

    enum UltKind { UK_OWNED, UK_STATIC, UK_OPAQUE };

    struct Place {
        VarDef *rootv = nullptr;
        vector<int> path;
        VarDef *ultv = nullptr;
        int ultkind = UK_OPAQUE;
        bool refcrossed = false;
        bool readsref = false;  // Its path reads a reference stored in a field.
        bool lenmut = false;    // A grow/shrink operation can target it.
        bool slice = false;     // Its length is a slice's, held in a slot.
        bool inelem = false;    // Of a type an array element can have.
        // A limited array's static capacity, which its length never exceeds;
        // -1 for every other place.
        int64_t cap = -1;
        TypeExpr *arr = nullptr;   // The array's type, for an array's place.
        VarDef *named = nullptr;   // The array an index type names that it is.
    };
    vector<Place> places;
    map<pair<VarDef *, vector<int>>, int> placeids;

    // Follows reference/slice provenance to the storage-owning variable.
    // A synthetic parameter root class (typeless VarDef) is opaque, but two
    // references in distinct classes are known-distinct roots (§10.2). An
    // inexact root names a scope the pointee outlives rather than its owner
    // (§9.5), so it says nothing about which storage this is. With `slot`,
    // what is sought is the slot a slice's length lives in, which a
    // reference to a slice is rooted at (§9.2): the chain stops at a slice
    // variable rather than following it on to the array it views. An
    // immutable reference or slice is followed through its initializer where
    // its provenance is a class of another body, which an inlined body's
    // parameter keeps.
    pair<int, VarDef *> UltOf(VarDef *v, bool slot = false) {
        // A T[:]& can point to a field of a holder. Its root owns the
        // slice slot, but the slice in that slot can view any array.
        if (!slot && v && IsSliceRef(v->type)) return { UK_OPAQUE, nullptr };
        auto r = ProvenanceOf(v, slot);
        if (r.first != UK_OPAQUE || (r.second && ownclasses.count(r.second))) return r;
        auto it = boundviews.find(v);
        if (it == boundviews.end()) return r;
        auto n = it->second;
        if (Is<ArrayLit>(n) || Is<StrLit>(n)) return r;
        auto s = StorageAt(n, slot);
        return s.first == UK_OPAQUE && !s.second ? r : s;
    }

    pair<int, VarDef *> ProvenanceOf(VarDef *v, bool slot) {
        auto top = [](VarDef *x) {
            while (x && x->componentowner) x = x->componentowner;
            return x;
        };
        for (auto guard = 0; guard < 16; guard++) {
            if (!v) return { UK_STATIC, nullptr };
            auto t = v->type;
            if (!t) return { UK_OPAQUE, top(v) };
            if (!IsRefOrSlice(t) || (slot && t->kind == TY_SLICE)) return { UK_OWNED, top(v) };
            if (!v->refrootknown || !v->ref.Exact()) return { UK_OPAQUE, nullptr };
            v = v->ref.Root();
        }
        return { UK_OPAQUE, nullptr };
    }

    static bool IsSliceRef(TypeExpr *t) {
        return t && t->kind == TY_REF && t->ref->sub->kind == TY_SLICE;
    }

    // Whether the field or element `cur` reads holds a reference or a slice,
    // so that what lies beyond it on a chain is the pointee of a stored
    // reference: storage the chain's root does not own. The node's own type
    // says so where the checker kept the reference; a decayed read falls
    // back to the declared field or element type, and a generic field whose
    // instantiation is not at hand counts as one.
    static bool ReadsStoredRef(Node *cur) {
        auto isref = [](TypeExpr *t) { return t && IsRefOrSlice(t); };
        if (isref(cur->exprtype)) return true;
        auto d = Is<Dot>(cur);
        auto ix = Is<Index>(cur);
        auto obj = d ? d->obj : ix ? ix->obj : nullptr;
        auto t = obj ? obj->exprtype : nullptr;
        if (!t) return false;
        if (t->kind == TY_REF) t = t->ref->sub;
        if (ix) {
            if (t->kind == TY_ARRAY) return isref(t->arr->sub);
            return t->kind == TY_SLICE && isref(t->sub);
        }
        auto ft = FieldTypeOf(d);
        return ft && (isref(ft) || ft->kind == TY_GENERIC);
    }

    // The declared type of the field a Dot reads, as its object's type
    // instantiates it; null for anything but a field.
    static TypeExpr *FieldTypeOf(Dot *d) {
        auto t = d->obj->exprtype;
        if (!t || d->fieldidx < 0) return nullptr;
        if (t->kind == TY_REF) t = t->ref->sub;
        TypeExpr *ft = nullptr;
        if (t->kind == TY_STRUCT) {
            auto inst = t->struc->inst;
            ft = inst ? inst->ftypes[d->fieldidx] : t->struc->st->fields[d->fieldidx].type;
        } else if (t->kind == TY_VARIANT) {
            auto v = t->var->variant;
            ft = v->fields[d->fieldidx].type;
            if (auto inst = t->var->adt->enu->inst)
                for (size_t vi = 0; vi < inst->en->variants.size(); vi++)
                    if (&inst->en->variants[vi] == v) ft = inst->vftypes[vi][d->fieldidx];
        }
        return ft;
    }

    // The static capacity of the limited array a variable or a field holds,
    // as declared: what a slice of it whole is never longer than, whatever
    // type the use converted it to. -1 for anything else.
    static int64_t DeclCap(Node *n) { return DeclSize(n, A_LIMITED); }
    // The length of a fixed array, likewise.
    static int64_t DeclLen(Node *n) { return DeclSize(n, A_FIXED); }
    static int64_t DeclSize(Node *n, ArrayKind kind) {
        if (auto u = Is<Unary>(n); u && u->op == T_BITAND) n = u->child;
        TypeExpr *t = nullptr;
        if (auto id = Is<Ident>(n)) t = id->vdef ? id->vdef->type : nullptr;
        else if (auto d = Is<Dot>(n)) t = FieldTypeOf(d);
        if (t && t->kind == TY_REF) t = t->ref->sub;
        if (!t || t->kind != TY_ARRAY || t->arr->akind != kind) return -1;
        return t->arr->size;
    }

    // The place of the array or slice of type t (a reference's pointee
    // included) at `path` under `root`; -1 where there is nothing to track.
    // `readsref`: the path reads a reference stored in a field (PlaceOf).
    int PlaceFor(VarDef *root, const vector<int> &path, TypeExpr *t, bool readsref = false) {
        if (t && t->kind == TY_REF) t = t->ref->sub;
        auto slice = t && t->kind == TY_SLICE;
        auto arr = t && t->kind == TY_ARRAY && t->arr->akind != A_FIXED;
        if (!slice && !arr) return -1;
        return InternPlace(root, path, t, arr ? t : nullptr, [&](Place &P) {
            // A leading crossing is the root reference's own: what lies past
            // it is in the storage that reference points into, as for the
            // root's own pointee. Any later one reads a stored reference.
            auto rootcross = !path.empty() && path[0] == -1 && root->type &&
                             root->type->kind == TY_REF;
            auto midcross =
                std::find(path.begin() + (rootcross ? 1 : 0), path.end(), -1) != path.end();
            P.refcrossed = midcross || (root->type && root->type->kind == TY_REF);
            P.readsref = readsref;
            if (!P.refcrossed) {
                P.ultkind = UK_OWNED;
                P.ultv = root;
            } else if (midcross) {
                P.ultkind = UK_OPAQUE;   // Reads a stored reference: target root unknown here.
            } else {
                // A slice's length is in the slot a reference to it names.
                auto [k, u] = UltOf(root, slice);
                P.ultkind = k;
                P.ultv = u;
            }
        });
    }

    // The place at `path` under `root` of t, a slice or an array other than
    // a fixed one: the one made before, or a new one, which `own` gives its
    // owner and crossings and which records `arr` as its array type.
    template<typename F>
    int InternPlace(VarDef *root, const vector<int> &path, TypeExpr *t, TypeExpr *arr, F own) {
        auto key = pair<VarDef *, vector<int>>(root, path);
        auto it = placeids.find(key);
        if (it != placeids.end()) return it->second;
        Place P;
        P.rootv = root;
        P.path = path;
        own(P);
        auto isarr = t->kind == TY_ARRAY;
        P.lenmut = isarr && t->arr->akind != A_VAR;
        P.arr = arr;
        if (isarr && t->arr->akind == A_LIMITED && t->arr->size >= 0) P.cap = t->arr->size;
        P.slice = !isarr;
        P.inelem = !isarr || (t->arr->akind != A_GROW && t->arr->akind != A_GROWSHRINK);
        auto id = (int)places.size();
        if (arr && !namedvars.empty()) P.named = NamedAt(root, path);
        if (P.named && !placed.insert(P.named).second) anysame = true;
        places.push_back(P);
        placeids[key] = id;
        return id;
    }

    // What an immutable reference to a struct was bound to, where that is a
    // variable or a field of one which stays the same storage for as long as
    // the reference is in scope: no stored reference is read on the way, and
    // one the path starts from is immutable itself.
    Node *BoundStruct(VarDef *v) const {
        auto it = boundviews.find(v);
        if (it == boundviews.end() || v->type->kind != TY_REF || v->type->ref->optional ||
            v->type->ref->sub->kind != TY_STRUCT)
            return nullptr;
        auto to = it->second;
        if (auto u = Is<Unary>(to); u && u->op == T_BITAND) to = u->child;
        auto n = to;
        for (; auto d = Is<Dot>(n); n = d->obj) {
            auto t = d->obj->exprtype;
            if (t && t->kind == TY_REF) t = t->ref->sub;
            if (d->fieldidx < 0 || !t || t->kind != TY_STRUCT || ReadsStoredRef(d)) return nullptr;
        }
        auto id = Is<Ident>(n);
        if (!id || !id->vdef || id->vdef == v || !id->vdef->type) return nullptr;
        auto t = id->vdef->type;
        if (t->kind == TY_REF && (t->ref->optional || id->vdef->isvar)) return nullptr;
        if (t->kind == TY_REF) t = t->ref->sub;
        return t->kind == TY_STRUCT ? to : nullptr;
    }

    // `crossed` reports a stored reference read on the way, whether or not
    // a place came of it. With `as`, n is read as that type rather than its
    // checked one: the declared type of a field whose use converted it.
    int PlaceOf(Node *n, bool *failidx = nullptr, bool *crossed = nullptr,
                TypeExpr *as = nullptr) {
        vector<int> path;
        auto readsref = false;
        auto root = PathOf(n, path, readsref, failidx, crossed, as);
        if (!root) return -1;
        // A variable's own type, and not a slice an array is converted to at
        // this use: the place is made once, for every use.
        auto id = Is<Ident>(n);
        auto t = as ? as : id && id->vdef->type ? id->vdef->type : n->exprtype;
        return PlaceFor(root, path, t, readsref);
    }

    // The variable n's path starts at, and in `path`, which holds what is
    // read past n from its end, the path from there; null for an expression
    // that is not such a path.
    VarDef *PathOf(Node *n, vector<int> &path, bool &readsref, bool *failidx = nullptr,
                   bool *crossed = nullptr, TypeExpr *as = nullptr) {
        VarDef *root = nullptr;
        auto inarg = false;
        for (auto cur = n;;) {
            if (auto id = Is<Ident>(cur)) {
                auto v = id->vdef;
                auto p = inarg ? nullptr : PassedFor(v);
                if (p && p->copy) {
                    v = p->copy;
                    p = nullptr;
                    inarg = true;
                }
                if (!p) {
                    // Through a reference that only names other storage, as an
                    // inlined call's reference parameter does.
                    auto to = path.empty() ? nullptr : BoundStruct(v);
                    if (!to) { root = v; break; }
                    if (path.back() == -1) path.pop_back();
                    cur = to;
                    if (auto tid = Is<Ident>(to); tid && tid->vdef->type->kind == TY_REF)
                        path.push_back(-1);
                    continue;
                }
                if (!p->arg) return nullptr;
                // On through the argument, whose names are the caller's. The
                // reference `&x` makes is the one the path read x by.
                inarg = true;
                if (!path.empty() && path.back() == -1) path.pop_back();
                cur = p->arg;
                if (auto u = Is<Unary>(cur); u && u->op == T_BITAND) cur = u->child;
                auto aid = Is<Ident>(cur);
                auto t = aid && aid->vdef ? aid->vdef->type : cur->exprtype;
                if (t && t->kind == TY_REF) path.push_back(-1);
                continue;
            }
            if (auto d = Is<Dot>(cur); d && d->fieldidx >= 0) {
                // A field holding a reference is a crossing of its own: the
                // place lies wherever that reference points, not in the
                // object the field belongs to.
                if ((as && cur == n) ? IsRefOrSlice(as) : ReadsStoredRef(d)) {
                    path.push_back(-1);
                    if (crossed) *crossed = true;
                    // It reads the reference stored there, unless the field
                    // holds the slice the place is, whose length lies in the
                    // field itself.
                    auto ft = cur == n ? (as ? as : FieldTypeOf(d)) : nullptr;
                    if (!ft || ft->kind != TY_SLICE) readsref = true;
                }
                path.push_back(d->fieldidx);
                if (d->obj->exprtype && d->obj->exprtype->kind == TY_REF) path.push_back(-1);
                cur = d->obj;
                continue;
            }
            if (Is<Index>(cur)) {
                if (failidx) *failidx = true;
                if (crossed && ReadsStoredRef(cur)) *crossed = true;
            }
            return nullptr;
        }
        std::reverse(path.begin(), path.end());
        return root;
    }

    // v was just initialized with a copy of the struct init names, so the
    // lengths within it are the ones of those arrays and slices.
    void CopiedLens(VarDef *v, Node *init) {
        if (!v->type || v->type->kind != TY_STRUCT || (!Is<Ident>(init) && !Is<Dot>(init))) return;
        auto id = Is<Ident>(init);
        if (id && (!id->vdef || id->vdef == v)) return;
        auto t = id ? id->vdef->type : FieldTypeOf((Dot *)init);
        for (size_t pid = 0, n = places.size(); pid < n; pid++) {
            if (places[pid].rootv != v) continue;
            vector<int> path(places[pid].path.rbegin(), places[pid].path.rend());
            if (t && t->kind == TY_REF) path.push_back(-1);
            auto readsref = false;
            auto root = PathOf(init, path, readsref);
            // Only one that has been named can have facts.
            if (auto it = placeids.find({ root, path }); root && it != placeids.end())
                ExactLenIs((int)pid, Term { true, LenBase(it->second), 0 });
        }
    }

    // The place a variable's own array/slice value occupies (used at
    // declarations and whole-variable assignments, where no obj node exists).
    int PlaceOfVar(VarDef *v) {
        if (!v) return -1;
        auto t = v->type;
        vector<int> path;
        while (v->componentowner) {
            path.push_back(v->componentfield);
            v = v->componentowner;
        }
        std::reverse(path.begin(), path.end());
        return PlaceFor(v, path, t);
    }

    // The slice or array an element of a tracked resizable or limited array
    // holds (`adj[v]`, `g.rows[i]`): one place for all the elements, its
    // length lying in the array's storage, which is where a reference to an
    // element would measure it -- so an element write, a refill among them
    // (GrowShrinkKill), or an overwrite of the array is a kill, and nothing
    // else is: a resize moves no element, and the slots a shrink drops keep
    // their values. It has the array's owner: a variable, the root class of
    // a reference parameter the array is reached through (PlaceFor), or
    // storage unknown here. -1 for any other expression.
    int ElemPlaceOf(Node *n) {
        auto ix = Is<Index>(n);
        auto t = n->exprtype;
        if (!ix || !t || (t->kind != TY_SLICE && t->kind != TY_ARRAY)) return -1;
        if (t->kind == TY_ARRAY && t->arr->akind == A_FIXED) return -1;
        auto at = ix->obj->exprtype;
        if (at && at->kind == TY_REF) at = at->ref->sub;
        if (!at || at->kind != TY_ARRAY || at->arr->akind == A_FIXED) return -1;
        auto apid = PlaceOf(ix->obj);
        if (apid < 0) return -1;
        auto path = places[apid].path;
        path.push_back(-2);
        auto arr = t->kind == TY_ARRAY ? t : nullptr;
        return InternPlace(places[apid].rootv, path, t, arr, [&](Place &P) {
            P.ultkind = places[apid].ultkind;
            P.ultv = places[apid].ultv;
            P.refcrossed = true;
            P.readsref = places[apid].readsref;
        });
    }

    // The exact length of a fresh array value, when its construction states
    // it: a literal's element count, a [v; n] fill count, [..cap]'s zero, a
    // string literal's byte count.
    Term FreshLenOf(Node *init) {
        if (auto al = Is<ArrayLit>(init)) {
            if (al->capexpr) return Term { true, Zero(), 0 };
            if (al->fillval) return TermOf(al->fillcount);
            return Term { true, Zero(), (int64_t)al->elems.size() };
        }
        if (auto sl = Is<StrLit>(init))
            return Term { true, Zero(), (int64_t)sl->val.size() };
        if (auto c = Is<Call>(init); c && c->exprtype && c->exprtype->kind != TY_INT)
            return CallResult(c, 0);   // As its callee promises.
        return {};
    }

    // ------------------------------------------------------------------
    // Per-spec analysis state.

    set<VarDef *> addrof;     // Address taken (&x, for &x, match &b), incl. owned ults.
    set<VarDef *> intvars;    // Integer variables seen (call-kill candidates).
    set<VarDef *> u64ok;      // Local u64 variables proven to stay within [0, i64.max].
    unordered_map<VarDef *, VarDef *> boundarr;   // Immutable array ref -> target var.
    unordered_map<VarDef *, Node *> boundviews;   // Immutable ref or slice -> its initializer.
    set<VarDef *> wdecl;      // Single-name, initialized declarations.
    set<VarDef *> wbad;       // A write shape that defeats invariant tracking.
    struct WKinds { bool inc = false, dec = false, setw = false; };
    map<VarDef *, WKinds> wkinds;
    map<VarDef *, set<int>> relpids;   // Var -> places it indexes or bounds.

    struct Cand {
        bool ge0 = true;         // v >= 0 preserved by every write.
        bool wrapfree = true;    // No write can wrap at the variable's width.
        // Every plain assignment `v = e` (not the declaration) provably
        // lowers or keeps v (setdec), or raises or keeps it (setinc).
        bool setdec = true, setinc = true;
        // Surviving `v <= len(P) + c` candidates, (P, c); the declaration
        // decides c (RecordSet).
        vector<pair<int, int64_t>> le;
        bool declseen = false;
    };
    map<VarDef *, Cand> cands;
    // Global integer variables that are nonnegative at every program point:
    // established by their initializer and preserved by every write in every
    // live body and every global's initializer (validated in RunAll's first
    // phase, granted in the second).
    // Globals are the idiomatic home for parser/cursor state, whose upper
    // bound comes from a loop condition but whose lower bound has nowhere
    // else to come from.
    map<VarDef *, bool> gge0;
    set<VarDef *> gaddr;   // Globals whose address is taken anywhere.

    // Granted invariants for the judging pass.
    set<VarDef *> ge0;
    // While ValidateGlobalInvariants walks a tree: every candidate of gge0
    // still standing is assumed (Ge0) and recorded (CandOf) without being
    // copied into ge0 and cands, of which a tree writes a handful.
    bool seedglobals = false;

    bool GlobalCand(VarDef *v) {
        auto it = gge0.find(v);
        return it != gge0.end() && it->second;
    }
    bool Ge0(VarDef *v) { return ge0.count(v) || (seedglobals && GlobalCand(v)); }
    // v's candidate state, made on its first write while validating the
    // globals; null for a variable that is no candidate.
    Cand *CandOf(VarDef *v) {
        auto it = cands.find(v);
        if (it != cands.end()) return &it->second;
        if (!seedglobals || !GlobalCand(v)) return nullptr;
        auto &c = cands[v];
        c.declseen = true;
        return &c;
    }
    map<VarDef *, vector<pair<int, int64_t>>> lelen;   // v <= len(P) + c, as (P, c).
    // The places the body re-binds (RebindKill), such as an inlined slice
    // or reference parameter declared anew in each iteration of a loop.
    set<int> rebound;
    map<VarDef *, int> mono;   // +1 nondecreasing / -1 nonincreasing, wrap-free.

    bool Reach(VarDef *v) {
        return v && (v->isglobal || v->captured || addrof.count(v) != 0);
    }

    // ------------------------------------------------------------------
    // Interprocedural state.

    // What a body may do to storage its caller can see: resize or overwrite
    // it (params, vars), or write an integer in it (intparams, intvars). A
    // parameter stands for its root class -- every argument bound to a
    // member of the class -- and a write the analysis cannot attribute to
    // any of these makes the summary opaque, which a caller treats as the
    // blanket kill. `grown` and `grownvars` are storage whose arrays it may
    // only make longer, which keeps what bounds an index below their lengths.
    struct Effects {
        set<int> params, grown, intparams;
        set<VarDef *> vars, grownvars, intvars;
        bool opaque = false, intopaque = false;
        bool operator==(const Effects &o) const {
            return params == o.params && intparams == o.intparams && vars == o.vars &&
                   intvars == o.intvars && opaque == o.opaque && intopaque == o.intopaque &&
                   grown == o.grown && grownvars == o.grownvars;
        }
        void Merge(const Effects &o) {
            params.insert(o.params.begin(), o.params.end());
            grown.insert(o.grown.begin(), o.grown.end());
            grownvars.insert(o.grownvars.begin(), o.grownvars.end());
            intparams.insert(o.intparams.begin(), o.intparams.end());
            vars.insert(o.vars.begin(), o.vars.end());
            intvars.insert(o.intvars.begin(), o.intvars.end());
            opaque = opaque || o.opaque;
            intopaque = intopaque || o.intopaque;
        }
    };
    map<FnSpec *, Effects> effects;
    // The same of the code as written, from RefuteAll: the optimizer leaves
    // no body to summarize of a function it inlines everywhere.
    map<FnSpec *, Effects> written;
    Effects *effsum = nullptr;   // Where the current walk records effects, while summarizing.
    set<VarDef *> ownvars;       // Variables this body declares, parameters included.
    map<VarDef *, vector<int>> classparams;   // Parameter root class -> member indices.
    set<VarDef *> ownclasses;    // The root classes of this body's own parameters.

    // Whether place P is reached through a reference this body was handed
    // (rooted at one of its own parameter classes) and v is a variable it
    // declares itself, a by-value parameter included: that reference was
    // formed before the body ran, so it names none of the storage v owns.
    // KillClassWrite applies the same rule from the other side.
    bool HandedApart(const Place &P, VarDef *v) {
        return P.ultkind == UK_OPAQUE && P.ultv && ownclasses.count(P.ultv) &&
               OwnerTarget(v).kind == TG_OWN;
    }

    // The call graph over live specializations: callees per caller, the
    // number of ordinary call sites per callee, and the callees also reached
    // some way a site cannot describe (a thread spawn, print's format
    // overloads, an export's C wrapper), plus the order every callee
    // precedes its callers in.
    map<FnSpec *, vector<FnSpec *>> callees;
    map<FnSpec *, int> nsites;
    set<FnSpec *> opaquesites;
    vector<FnSpec *> calleesfirst;

    // A specialization's interface bases, in the order its site matrix uses
    // them: the constant zero first, then one per parameter that is a
    // machine integer (its value) or an array, slice, or reference to one
    // (its length).
    struct Iface {
        vector<pair<bool, int>> bases;   // (is a length, parameter index); [0] is zero.
    };
    map<FnSpec *, Iface> ifaces;

    // What the analyzed call sites of one specialization jointly prove about
    // its interface bases: c[X * n + Y] is the weakest `X <= Y + c` any site
    // established, INF where some site could not, over `seen` sites.
    struct Sites {
        int seen = 0;
        bool viable = true;
        vector<int64_t> c;
        // The pairs of parameters, the lower index first, that some site may
        // have handed one storage (ArgsApart).
        set<pair<int, int>> overlap;
    };
    map<FnSpec *, Sites> sites;

    // Whether every call of sp has been analyzed, and nothing reaches it any
    // other way.
    bool SitesKnown(FnSpec *sp) {
        if (!sp || opaquesites.count(sp)) return false;
        auto sit = sites.find(sp);
        auto nit = nsites.find(sp);
        return sit != sites.end() && nit != nsites.end() && sit->second.seen > 0 &&
               sit->second.seen == nit->second;
    }

    // Whether the storage of two of this body's parameter classes is never
    // one: by a `distinct` parameter, a claim every call is checked for
    // (§7.1), or by what each call passes.
    bool ClassesApart(VarDef *x, VarDef *y) {
        auto xi = classparams.find(x), yi = classparams.find(y);
        if (x == y || !judging || xi == classparams.end() || yi == classparams.end()) return false;
        auto &ps = judging->sf->params;
        for (auto &is : { xi->second, yi->second })
            for (auto i : is) if (i < (int)ps.size() && ps[i].isdistinct) return true;
        if (!SitesKnown(judging)) return false;
        auto &over = sites[judging].overlap;
        for (auto i : xi->second)
            for (auto j : yi->second)
                if (over.count({ std::min(i, j), std::max(i, j) })) return false;
        return true;
    }

    // The storage a reference or slice expression leads to, as UltOf
    // classifies it.
    pair<int, VarDef *> StorageAt(Node *n, bool slot = false) {
        if (auto u = Is<Unary>(n); u && u->op == T_BITAND) n = u->child;
        else if (auto se = Is<SliceExpr>(n)) n = se->obj;
        for (;;) {
            if (auto id = Is<Ident>(n))
                return id->vdef ? UltOf(id->vdef, slot) : pair<int, VarDef *>(UK_OPAQUE, nullptr);
            auto d = Is<Dot>(n);
            auto ix = Is<Index>(n);
            if ((!d && !ix) || ReadsStoredRef(n)) return { UK_OPAQUE, nullptr };
            n = d ? d->obj : ix->obj;
        }
    }

    // Whether two arguments, references or slices whose evaluation changed
    // nothing tracked, lead to storage that is never one.
    bool ArgsApart(Node *x, Node *y) {
        auto target = [&](Node *n) {
            if (Is<ArrayLit>(n) || Is<StrLit>(n)) return Target { TG_NONE };
            auto [k, u] = StorageAt(n);
            return UltTarget(k, u);
        };
        auto a = target(x), b = target(y);
        if (a.kind == TG_NONE || b.kind == TG_NONE) return true;
        if (a.kind == TG_OPAQUE || b.kind == TG_OPAQUE) return false;
        if (a.kind == TG_CLASS && b.kind == TG_CLASS) return ClassesApart(a.v, b.v);
        if (a.kind == TG_CLASS) std::swap(a, b);
        if (b.kind == TG_CLASS) return a.kind == TG_OWN && ownclasses.count(b.v);
        return a.v != b.v;
    }

    // ------------------------------------------------------------------
    // Index and bound types (§3.11). A value of one is below its array's
    // length (at most it, for a bound) whenever it can be observed, and the
    // array never shrinks, so the axiom holds against the length's current
    // generation. Each such array has a place from the prescan on, so that
    // every kill of its length reaches it.

    set<VarDef *> indexarrays;       // Every array an index type names.
    map<VarDef *, int> ixpid;        // Its place in this body.
    // One-shot bases standing for a value of an index or bound type read out
    // of storage: its array's place and the slack (-1, or 0 for a bound).
    map<int, pair<int, int>> tmplen;

    void IndexPlaces() {
        ixpid.clear();
        tmplen.clear();
        for (auto a : indexarrays) ixpid[a] = PlaceOfVar(a);
    }

    // ------------------------------------------------------------------
    // References to the arrays index types name. One that is the same such
    // array, or the same root struct owning one, wherever it is bound (a
    // library function's `g: Graph&` that every call passes one global) is
    // that global in the whole program. Its places are then the global's under
    // other names, and have its length (DistsFrom), whether or not the call
    // was inlined.

    struct Named { VarDef *is = nullptr; bool many = false; };
    struct RefBind { VarDef *v; Node *to; VarDef *from; };
    set<VarDef *> namedvars;                        // Those arrays and their owners.
    map<pair<VarDef *, int>, VarDef *> namedparts;  // An owner and a field: the array.
    set<StructInst *> namedowners;                  // The types of the owners.
    unordered_map<VarDef *, Named> refnames;        // What each reference bound is.
    vector<RefBind> refbinds;
    set<VarDef *> placed;                           // The arrays with a place in this body.
    bool anysame = false;                           // Whether one has several.

    void FindNamedVars() {
        for (auto a : indexarrays) {
            if (!IsArrayKind(a->type, A_GROW)) continue;   // The type has the length.
            namedvars.insert(a);
            for (auto v = a; v->componentowner; v = v->componentowner) {
                auto t = v->componentowner->type;
                namedparts[{ v->componentowner, v->componentfield }] = v;
                namedvars.insert(v->componentowner);
                if (t && t->kind == TY_STRUCT && t->struc->inst) namedowners.insert(t->struc->inst);
            }
        }
    }

    bool MayBeNamed(const VarDef *v) const {
        auto t = v && !v->isvar && !v->isglobal ? v->type : nullptr;
        if (!t || t->kind != TY_REF || t->ref->optional) return false;
        t = t->ref->sub;
        return IsArrayKind(t, A_GROW) || (t->kind == TY_STRUCT && namedowners.count(t->struc->inst));
    }

    // One binding of a reference: to what an expression names, or to what
    // another variable does. One that is neither says it may be anything.
    void BindRef(VarDef *v, Node *to, VarDef *from = nullptr) {
        if (!MayBeNamed(v)) return;
        refnames[v];
        refbinds.push_back({ v, to, from });
    }

    void BindRefs(Node *n) {
        if (auto vd = Is<VarDecl>(n)) {
            for (size_t i = 0; i < vd->defs.size(); i++)
                BindRef(vd->defs[i], vd->defs.size() == vd->inits.size() ? vd->inits[i] : nullptr);
        } else if (auto a = Is<Assign>(n); a && a->op == T_DOTASSIGN) {
            // A tail call made a loop rebinds a parameter that is no `var`.
            if (auto id = Is<Ident>(a->lval)) BindRef(id->vdef, a->rhs);
        } else if (auto c = Is<Call>(n)) {
            auto params = [&](FnSpec *sp) {
                auto an = c->ArgNodes();
                for (size_t i = 0; i < sp->params.size(); i++)
                    BindRef(sp->params[i], c->builtin < 0 && i < an.size() ? an[i] : nullptr);
            };
            if (c->spec) params(c->spec);
            for (auto d : c->dispatch) params(d);
            for (size_t i = 0; i < c->fvparams.size(); i++)
                BindRef(c->fvparams[i], i < c->args.size() ? c->args[i] : nullptr);
            // The callee reads its free variable as the copy the call passes.
            for (auto [v, copy] : c->fvremap) BindRef(v, nullptr, copy);
        }
    }

    Named NamedOf(VarDef *v) const {
        if (namedvars.count(v)) return { v };
        auto it = refnames.find(v);
        return it == refnames.end() ? Named { nullptr, true } : it->second;
    }

    Named NamedPart(Named of, int field) const {
        if (!of.is) return of;
        auto it = namedparts.find({ of.is, field });
        return it == namedparts.end() ? Named { nullptr, true } : Named { it->second };
    }

    Named NamedBy(Node *n) const {
        if (auto u = Is<Unary>(n); u && u->op == T_BITAND) n = u->child;
        if (auto id = Is<Ident>(n)) return NamedOf(id->vdef);
        auto d = Is<Dot>(n);
        if (!d || d->fieldidx < 0 || ReadsStoredRef(d)) return { nullptr, true };
        return NamedPart(NamedBy(d->obj), d->fieldidx);
    }

    // The meet over all bindings. A reference bound only to ones not yet
    // settled is left open, so that a recursive call passing on its caller's
    // own parameter does not decide against it.
    void SettleNamedRefs() {
        for (auto sp : opaquesites)
            for (auto p : sp->params) if (MayBeNamed(p)) refnames[p] = { nullptr, true };
        for (auto changed = !refbinds.empty(); changed;) {
            changed = false;
            for (auto &b : refbinds) {
                auto &to = refnames[b.v];
                if (to.many) continue;
                auto from = b.to ? NamedBy(b.to) : NamedOf(b.from);
                if (from.many || (from.is && to.is && from.is != to.is)) to = { nullptr, true };
                else if (from.is && !to.is) to = from;
                else continue;
                changed = true;
            }
        }
    }

    // The array an index type names that lies at `path` under `root`, if any.
    VarDef *NamedAt(VarDef *root, const vector<int> &path) const {
        auto at = NamedOf(root);
        for (size_t i = root->isglobal || path.empty() || path[0] != -1 ? 0 : 1;
             at.is && i < path.size(); i++)
            at = NamedPart(at, path[i]);
        return at.is && indexarrays.count(at.is) ? at.is : nullptr;
    }

    // The array whose current length b is, if an index type names it.
    VarDef *NamedLen(const Base &b) {
        return b.kind == BK_LEN && LenBase(b.id) == b ? places[b.id].named : nullptr;
    }

    // The place and slack of base b's index type, or a pid of -1.
    pair<int, int> IndexBoundOf(const Base &b) {
        if (b.kind == BK_TMP) {
            auto it = tmplen.find(b.id);
            return it == tmplen.end() ? pair { -1, 0 } : it->second;
        }
        if (b.kind != BK_VAR) return { -1, 0 };
        auto t = varof[b.id]->type;
        if (!IsIndexT(t) || t->ix->opt) return { -1, 0 };
        auto it = ixpid.find(t->ix->arr);
        return { it == ixpid.end() ? -1 : it->second, t->ix->upto ? 0 : -1 };
    }

    // A value of index or bound type t that no other term names: a fresh
    // base, non-negative, below the array's length.
    Term IndexTypeTerm(TypeExpr *t) {
        if (mode == M_KILLS || !IsIndexT(t) || t->ix->opt) return {};
        auto at = t->ix->arr ? t->ix->arr->type : nullptr;
        auto hi = t->intstorage == IS_U64 ? LENMAX
                                          : std::min(IntRange(t->intstorage).second, LENMAX);
        if (at && IsArrayKind(at, A_FIXED) && at->arr->size >= 0) {
            auto upper = at->arr->size + (t->ix->upto ? 0 : -1);
            if (upper < 0) return {};
            auto m = TmpBase();
            tmpival[m.id] = { 0, std::min(hi, std::min(upper, LENMAX)) };
            return Term { true, m, 0 };
        }
        auto it = ixpid.find(t->ix->arr);
        if (it == ixpid.end() || it->second < 0) return {};
        auto m = TmpBase();
        tmpival[m.id] = { 0, hi };
        tmplen[m.id] = { it->second, t->ix->upto ? 0 : -1 };
        return Term { true, m, 0 };
    }

    // An optional index variable read where a test showed it holds an index:
    // the variable's own term, with what the index type says of it.
    Term NarrowedIndexTerm(Ident *id) {
        auto t = IndexTypeTerm(id->exprtype);
        if (!t.ok || !IntBaseVar(id->vdef)) return t;
        auto v = Term { true, VarBase(id->vdef), 0 };
        if (auto it = tmplen.find(t.b.id); it != tmplen.end() && it->second.first >= 0)
            AddFactB(v.b, LenBase(it->second.first), it->second.second);
        if (auto it = tmpival.find(t.b.id); it != tmpival.end())
            AddFactB(v.b, Zero(), it->second.second);
        return v;
    }

    // ------------------------------------------------------------------
    // The query: prove l <= r + c from facts + axioms, by shortest path.

    bool Query(Base l, Base r, int64_t c) {
        auto d = Dist(l, r);
        return d != INF && d <= c;
    }

    // The smallest c for which `l <= r + c` is provable, INF when nothing is.
    int64_t Dist(Base l, Base r) {
        if (l == r) return 0;
        return DistsFrom(l, span(&r, 1))[0];
    }

    // Whether n nodes have a cycle of negative length among the edges: paths
    // from everywhere still shorten in the last round only around one. The
    // sums are exact, since clamped ones (SatAdd) stop shortening around a
    // cycle of a large length too.
    template<typename Edges> static bool NegativeCycle(size_t n, const Edges &edges) {
        struct Wide {   // hi * CCAP + lo, with 0 <= lo < CCAP.
            int64_t hi = 0, lo = 0;
            Wide operator+(int64_t w) const {
                auto r = Wide { hi + (w >> 60), lo + (w & (CCAP - 1)) };
                if (r.lo >= CCAP) { r.lo -= CCAP; r.hi++; }
                return r;
            }
            bool operator<(const Wide &o) const { return hi != o.hi ? hi < o.hi : lo < o.lo; }
        };
        small_vector<Wide, 16> dist;
        dist.resize(n);
        for (size_t round = 0; round < n; round++) {
            auto changed = false;
            for (auto &e : edges) {
                auto nd = dist[e.a] + e.w;
                if (nd < dist[e.b]) { dist[e.b] = nd; changed = true; }
            }
            if (!changed) return false;
        }
        return true;
    }

    // The flow's facts and the axioms of the bases they name, as a graph: an
    // edge says `nodes[a] <= nodes[b] + w`. It is kept from one query to the
    // next while the flow stays as it is (Flow::ver). What else the axioms
    // are read from (ge0, lelen, ixpid) changes only between walks, each of
    // which starts from a flow of its own.
    struct Edge {
        int a, b;
        int64_t w;
        bool operator==(const Edge &) const = default;
    };
    vector<Base> nodes;
    vector<Edge> edges;
    int graphver = 0;

    int NodeAt(const Base &b) {
        for (size_t i = 0; i < nodes.size(); i++) if (nodes[i] == b) return (int)i;
        return -1;
    }
    int NodeOf(const Base &b) {
        if (auto i = NodeAt(b); i >= 0) return i;
        nodes.push_back(b);
        return (int)nodes.size() - 1;
    }

    // The axioms of the nodes from `from` on, and of the length bases those
    // name in turn.
    void Axioms(size_t from) {
        for (size_t n = from; n < nodes.size(); n++) {
            auto b = nodes[n];
            auto i = (int)n;
            if (b.kind == BK_LEN) {
                edges.push_back({ 0, i, 0 });              // 0 <= len.
                // len <= 2^48 (§10.4), or a limited array's capacity.
                auto cap = places[b.id].cap;
                edges.push_back({ i, 0, cap >= 0 && cap < LENMAX ? cap : LENMAX });
            } else if (b.kind == BK_TMP) {
                auto it = tmpival.find(b.id);
                if (it != tmpival.end()) {
                    edges.push_back({ 0, i, SatSub(0, it->second.first) });
                    edges.push_back({ i, 0, it->second.second });
                }
            } else if (b.kind == BK_VAR) {
                auto v = varof[b.id];
                auto t = v->type;
                if (t && t->kind == TY_INT && IntBits(t->intstorage) < 64) {
                    auto [lo, hi] = IntRange(t->intstorage);
                    edges.push_back({ 0, i, -lo });
                    edges.push_back({ i, 0, hi });
                }
                if (Ge0(v)) edges.push_back({ 0, i, 0 });
                if (IsIndexT(t) && !t->ix->opt) {
                    edges.push_back({ 0, i, 0 });   // Unsigned, u64 too.
                    auto at = t->ix->arr ? t->ix->arr->type : nullptr;
                    if (at && IsArrayKind(at, A_FIXED) && at->arr->size >= 0) {
                        auto upper = at->arr->size + (t->ix->upto ? 0 : -1);
                        if (upper >= 0) edges.push_back({ i, 0, std::min(upper, LENMAX) });
                    }
                }
                // Granted v <= len(P) + c invariants.
                auto it = lelen.find(v);
                if (it != lelen.end())
                    for (auto [pid, c] : it->second)
                        if (LeLenHolds(b, v, pid)) edges.push_back({ i, NodeOf(LenBase(pid)), c });
            }
            // Index and bound types: v <= len(P) + slack.
            if (ixpid.empty()) continue;
            auto [pid, slack] = IndexBoundOf(b);
            if (pid >= 0) edges.push_back({ i, NodeOf(LenBase(pid)), slack });
        }
    }

    void BuildGraph() {
        nodes.assign(1, Zero());
        edges.clear();
        for (auto &f : flow.facts) {
            auto a = NodeOf(f.l);
            edges.push_back({ a, NodeOf(f.r), f.c });
        }
        Axioms(0);
    }

    // Shortest paths from `l` to each base in `to`: one run serves every
    // target, which is what relating a call's arguments pairwise needs.
    // With `rev`, the paths run the other way: from each base in `to` to `l`.
    // `cycle` reports whether the facts contradict one another instead.
    small_vector<int64_t, 4> DistsFrom(Base l, span<const Base> to, bool rev = false,
                                       bool *cycle = nullptr) {
        if (!flow.ver || graphver != flow.ver) {
            BuildGraph();
            graphver = flow.ver;
        } else {
            #ifndef NDEBUG
            auto n = nodes;
            auto e = edges;
            BuildGraph();
            assert(n == nodes && e == edges);   // Else a change of the flow did not call Changed.
            #endif
        }
        // Bases no fact names join for this query.
        auto nnodes = nodes.size(), nedges = edges.size();
        auto start = NodeOf(l);
        for (auto &b : to) NodeOf(b);
        Axioms(nnodes);
        // One array's length under its several names. A name that no node has is
        // left out, since nothing is known by it: with an inlined call each
        // having its own, the names of a body can be many.
        if (anysame) {
            struct FirstName { VarDef *a; int node; };
            small_vector<FirstName, 4> first;
            for (size_t i = 0; i < nodes.size(); i++) {
                auto a = NamedLen(nodes[i]);
                if (!a) continue;
                auto it = std::find_if(first.begin(), first.end(),
                                       [&](auto &f) { return f.a == a; });
                if (it == first.end()) { first.push_back({ a, (int)i }); continue; }
                edges.push_back({ (int)i, it->node, 0 });
                edges.push_back({ it->node, (int)i, 0 });
            }
        }
        // What a simd loop may assume of the values it tests on entry.
        if (assuming)
            for (size_t k = 0; k < assuming->abases.size(); k++) {
                auto i = assumemask >> k & 1 ? NodeAt(assuming->abases[k]) : -1;
                if (i < 0) continue;
                auto &as = assuming->facts->assumes[k];
                edges.push_back({ 0, i, SatSub(0, as.lo) });
                edges.push_back({ i, 0, as.hi });
            }
        if (cycle) {
            *cycle = NegativeCycle(nodes.size(), edges);
            nodes.resize(nnodes);
            edges.resize(nedges);
            return {};
        }
        small_vector<int64_t, 16> dist;
        dist.resize(nodes.size(), INF);
        dist[start] = 0;
        for (size_t round = 0; round < nodes.size(); round++) {
            auto changed = false;
            for (auto &e : edges) {
                auto a = rev ? e.b : e.a, b = rev ? e.a : e.b;
                if (dist[a] == INF) continue;
                auto nd = SatAdd(dist[a], e.w);
                if (nd < dist[b]) { dist[b] = nd; changed = true; }
            }
            if (!changed) break;
        }
        small_vector<int64_t, 4> r;
        for (auto &b : to) r.push_back(dist[NodeAt(b)]);
        nodes.resize(nnodes);
        edges.resize(nedges);
        return r;
    }

    // ------------------------------------------------------------------
    // Constant intervals. The difference domain relates two bases at a time,
    // so it cannot name `a * b` or `a + b` at all; what it can do is read off
    // each operand's constant bounds and combine those, which is enough for
    // the row-major index shapes (`y * W + x` against a `W * H` length).

    struct Ival { bool ok = false; int64_t lo = 0, hi = 0; };

    // The tightest constant bounds the facts prove for a term's value. Both
    // ends must be finite: an interval open at either end says nothing a
    // product or a sum could use, and every bound produced here stays inside
    // CCAP, so the arithmetic below cannot leave the range the facts and the
    // machine agree on.
    Ival BoundsOf(const Term &t) {
        if (!t.ok || t.off < -CCAP || t.off > CCAP) return {};
        if (t.b.kind == BK_ZERO) return Ival { true, t.off, t.off };
        auto up = Dist(t.b, Zero());   // b <= up.
        if (up > CCAP - t.off) return {};
        auto dn = Dist(Zero(), t.b);   // 0 <= b + dn, i.e. b >= -dn.
        if (dn > CCAP + t.off) return {};
        auto hi = up + t.off, lo = t.off - dn;
        if (lo > hi) return {};   // Contradictory facts prove nothing usable.
        return Ival { true, lo, hi };
    }

    // A walk-time query that leaves the flow and the memo as they were.
    vector<Node *> *derivedlog = nullptr;
    struct TemporaryFacts {
        BCE &b;
        Flow flow;
        vector<Node *> log, *outer;
        TemporaryFacts(BCE &b) : b(b), flow(b.flow), outer(b.derivedlog) { b.derivedlog = &log; }
        ~TemporaryFacts() {
            b.derivedlog = outer;
            for (auto x : log) b.derived.erase(x);
            b.flow = std::move(flow);
        }
    };

    // ------------------------------------------------------------------
    // Lane ranges (Ast::lanefacts): the intervals the lowering of a `simd
    // for` reads. Recording one only observes: the flow is put back and a
    // term derived to answer it is forgotten, so the walk goes on to judge
    // exactly what it would have judged.

    // What a loop assumes of a value it tests on entry: [-2^30, 2^30), so
    // that a sum of two such values still fits 32 bits.
    static constexpr int64_t LANEMAX = int64_t(1) << 30;
    struct LaneRec {
        Ast::LaneFacts *facts;
        vector<Base> abases;             // The base each of facts->assumes bounds.
        unordered_set<const void *> noted;
    };
    vector<LaneRec> lanerecs;            // The simd loops around the walk, outermost first.
    const LaneRec *assuming = nullptr;   // Whose assumptions DistsFrom adds...
    uint32_t assumemask = 0;             // ...and which of them.

    static bool Fits32(const Ival &iv) {
        return iv.ok && iv.lo >= INT32_MIN && iv.hi <= INT32_MAX;
    }
    static bool Wide(TypeExpr *t) {
        return t && t->kind == TY_INT && t->intstorage != IS_VARINT && IntBits(t->intstorage) == 64;
    }

    // What is known of one value for one loop: the interval the facts
    // bound it by, and where that does not fit 32 bits, one that does once
    // the assumptions `needs` hold.
    struct LaneIv {
        Ival held, fit;
        uint32_t needs = 0;
    };

    // From the facts, for a term in the state the walk is in. A term that
    // may have wrapped is not the value (NoWrap).
    LaneIv LaneOf(const LaneRec &rec, const Term &t) {
        LaneIv x;
        if (!t.ok) return x;
        auto bounds = [&] { return NoWrap(t, IS_I64) ? BoundsOf(t) : Ival {}; };
        x.held = bounds();
        if (Fits32(x.held) || rec.abases.empty()) return x;
        assuming = &rec;
        assumemask = (uint32_t)((uint64_t(1) << rec.abases.size()) - 1);
        if (Fits32(bounds())) {
            // The fewest of the assumptions that fit it.
            for (size_t k = 0; k < rec.abases.size(); k++) {
                assumemask &= ~(1u << k);
                if (!Fits32(bounds())) assumemask |= 1u << k;
            }
            x.fit = bounds();
            x.needs = assumemask;
        }
        assuming = nullptr;
        return x;
    }

    // What the loop's record holds under `key`.
    static LaneIv LaneRecorded(const LaneRec &rec, const void *key) {
        LaneIv x;
        auto hit = rec.facts->held.find(key);
        if (hit != rec.facts->held.end()) x.held = { true, hit->second.lo, hit->second.hi };
        auto ait = rec.facts->assumed.find(key);
        if (ait != rec.facts->assumed.end()) {
            x.fit = { true, ait->second.lo, ait->second.hi };
            x.needs = ait->second.needs;
        }
        return x;
    }

    // Of an operand, from what was recorded when it was walked: its value
    // then, whatever has changed since.
    LaneIv LaneOperand(const LaneRec &rec, Node *n) {
        LaneIv x;
        if (!n) return x;
        if (auto lit = Is<IntLit>(n)) {
            if (!lit->uns && lit->val > -CCAP && lit->val < CCAP) x.held = { true, lit->val, lit->val };
            return x;
        }
        x = LaneRecorded(rec, n);
        auto t = n->exprtype;
        if (!x.held.ok && t && t->kind == TY_INT && t->intstorage != IS_VARINT && !IsIndexT(t) &&
            IntBits(t->intstorage) < 64) {
            auto [lo, hi] = IntRange(t->intstorage);
            x.held = { true, lo, hi };
        }
        return x;
    }

    // a + b, a - b or a * b of 64-bit integers from the operands' intervals:
    // inside CCAP no step of it can wrap.
    static Ival LaneArith(TType op, const Ival &a, const Ival &b) {
        if (!a.ok || !b.ok) return {};
        int64_t lo, hi;
        if (op == T_PLUS) {
            lo = SatAdd(a.lo, b.lo);
            hi = SatAdd(a.hi, b.hi);
        } else if (op == T_MINUS) {
            lo = SatSub(a.lo, b.hi);
            hi = SatSub(a.hi, b.lo);
        } else {
            int64_t p[4];
            if (!MulIn(a.lo, b.lo, p[0]) || !MulIn(a.lo, b.hi, p[1]) || !MulIn(a.hi, b.lo, p[2]) ||
                !MulIn(a.hi, b.hi, p[3]))
                return {};
            lo = std::min(std::min(p[0], p[1]), std::min(p[2], p[3]));
            hi = std::max(std::max(p[0], p[1]), std::max(p[2], p[3]));
        }
        if (lo <= -CCAP || hi >= CCAP || lo > hi) return {};
        return { true, lo, hi };
    }
    static LaneIv LaneEval(TType op, const LaneIv &a, const LaneIv &b) {
        LaneIv x;
        x.held = LaneArith(op, a.held, b.held);
        if (Fits32(x.held) || (!a.fit.ok && !b.fit.ok)) return x;
        auto f = LaneArith(op, a.fit.ok ? a.fit : a.held, b.fit.ok ? b.fit : b.held);
        if (Fits32(f)) {
            x.fit = f;
            x.needs = (a.fit.ok ? a.needs : 0) | (b.fit.ok ? b.needs : 0);
        }
        return x;
    }
    // Two accounts of the same value: both hold.
    static LaneIv LaneMeet(const LaneIv &a, const LaneIv &b) {
        LaneIv x;
        if (a.held.ok && b.held.ok)
            x.held = { true, std::max(a.held.lo, b.held.lo), std::min(a.held.hi, b.held.hi) };
        else x.held = a.held.ok ? a.held : b.held;
        if (x.held.ok && x.held.lo > x.held.hi) x.held = a.held.ok ? a.held : b.held;
        if (Fits32(x.held)) return x;
        // The one that needs the fewer assumptions.
        auto bits = [](uint32_t m) { int n = 0; for (; m; m &= m - 1) n++; return n; };
        auto &f = !b.fit.ok || (a.fit.ok && bits(a.needs) <= bits(b.needs)) ? a : b;
        x.fit = f.fit;
        x.needs = f.needs;
        return x;
    }

    // An interval of a u64's value holds only where it is at or above zero:
    // one that reaches below is of a difference that wrapped instead.
    static LaneIv LaneUnsigned(LaneIv x, TypeExpr *t) {
        if (!t || t->kind != TY_INT || t->intstorage != IS_U64) return x;
        if (x.held.ok && x.held.lo < 0) x.held = Ival {};
        if (x.fit.ok && x.fit.lo < 0) {
            x.fit = Ival {};
            x.needs = 0;
        }
        return x;
    }
    // The type n computes at, where it is a 64-bit integer (LaneWide).
    static TypeExpr *LaneType(Node *n) {
        if (auto id = Is<Ident>(n)) return id->vdef ? id->vdef->type : n->exprtype;
        if (auto c = Is<AsCast>(n)) return c->totype;
        if (auto b = Is<Binary>(n); b && !Wide(n->exprtype)) return OpType(b);
        if (auto b = Is<Binary>(n); b && Wide(OpType(b))) return OpType(b);
        return n->exprtype;
    }

    // Records x for `key`. A node the walk reaches twice holds what both
    // visits prove.
    void LaneStore(LaneRec &rec, const void *key, const LaneIv &x) {
        auto &held = rec.facts->held, &assumed = rec.facts->assumed;
        auto hull = [](Ast::LaneRange &r, const Ival &v) {
            r.lo = std::min(r.lo, v.lo);
            r.hi = std::max(r.hi, v.hi);
        };
        if (rec.noted.insert(key).second) {
            if (x.held.ok) held[key] = { x.held.lo, x.held.hi, 0 };
            if (x.fit.ok && !Fits32(x.held)) assumed[key] = { x.fit.lo, x.fit.hi, x.needs };
            return;
        }
        auto hit = held.find(key);
        auto ait = assumed.find(key);
        auto fit = (hit != held.end() && hit->second.lo >= INT32_MIN && hit->second.hi <= INT32_MAX) ||
                   ait != assumed.end();
        auto was = ait != assumed.end() ? ait->second
                                        : hit != held.end() ? hit->second : Ast::LaneRange {};
        if (ait != assumed.end()) assumed.erase(ait);
        if (hit != held.end()) {
            if (x.held.ok) hull(hit->second, x.held);
            else held.erase(hit);
        }
        auto now = Fits32(x.held) ? x.held : x.fit;
        if (fit && now.ok) {
            hull(was, now);
            was.needs |= Fits32(x.held) ? 0 : x.needs;
            if (was.needs) assumed[key] = was;
        }
    }

    // The variable a compound assignment or an increment is about to read
    // and write, where the lanes follow it; its intervals before the write,
    // one per loop around.
    VarDef *LaneStepVar(Node *n) {
        Node *lval = nullptr;
        if (auto a = Is<Assign>(n)) {
            if (a->op != T_ASSIGN && a->op != T_DOTASSIGN && !a->pointee) lval = a->lval;
        } else if (auto inc = Is<IncDec>(n)) {
            auto lt = inc->lval->exprtype;
            if (!(lt && lt->kind == TY_REF)) lval = inc->lval;
        }
        auto id = lval ? Is<Ident>(lval) : nullptr;
        auto v = id ? id->vdef : nullptr;
        return v && IntBaseVar(v) && Wide(v->type) ? v : nullptr;
    }
    vector<LaneIv> LaneBefore(Node *n) {
        vector<LaneIv> pre;
        auto v = LaneStepVar(n);
        if (!v) return pre;
        TemporaryFacts pure(*this);
        Term t { true, VarBase(v), 0 };
        for (auto &rec : lanerecs) pre.push_back(LaneOf(rec, t));
        return pre;
    }

    // Whether n computes a 64-bit integer, whatever its value converts to
    // where it is used (a node's own type is that of the slot it lands in).
    static bool LaneWide(Node *n) {
        if (Wide(n->exprtype)) return true;
        if (auto id = Is<Ident>(n)) return id->vdef && Wide(id->vdef->type);
        if (auto c = Is<AsCast>(n)) return Wide(c->totype);
        auto b = Is<Binary>(n);
        if (!b) return false;
        switch (b->op) {
            case T_PLUS: case T_MINUS: case T_MUL: case T_DIV: case T_MOD: case T_BITAND:
            case T_BITOR: case T_XOR: case T_SHL: case T_SHR:
                return Wide(OpType(b));
            default: return false;
        }
    }

    // After n was walked inside a simd loop: its value, or the variable it
    // wrote. What the facts say is met with what the operands' intervals
    // give, which no wrap the facts could not rule out takes away.
    void NoteLane(Node *n, const vector<LaneIv> &pre) {
        VarDef *wrote = nullptr;
        const void *key = n;
        Node *value = nullptr;      // What a plain write wrote.
        if (auto a = Is<Assign>(n)) {
            auto id = Is<Ident>(a->lval);
            if (!id || a->pointee || a->op == T_DOTASSIGN) return;
            wrote = id->vdef;
            if (a->op == T_ASSIGN) value = a->rhs;
        } else if (auto inc = Is<IncDec>(n)) {
            auto id = Is<Ident>(inc->lval);
            auto lt = inc->lval->exprtype;
            if (!id || (lt && lt->kind == TY_REF)) return;
            wrote = id->vdef;
        } else if (auto vd = Is<VarDecl>(n)) {
            for (size_t i = 0; i < vd->defs.size(); i++) {
                auto d = vd->defs[i];
                if (!d || !IntBaseVar(d) || !Wide(d->type)) continue;
                TemporaryFacts pure(*this);
                Term t { true, VarBase(d), 0 };
                for (auto &rec : lanerecs) {
                    auto x = LaneOf(rec, t);
                    if (vd->defs.size() == 1 && vd->inits.size() == 1)
                        x = LaneMeet(x, LaneOperand(rec, vd->inits[0]));
                    LaneStore(rec, d, LaneUnsigned(x, d->type));
                }
            }
            return;
        } else if (!LaneWide(n) || Is<IntLit>(n)) {
            return;
        }
        if ((Is<Assign>(n) || Is<IncDec>(n)) && !(wrote && IntBaseVar(wrote) && Wide(wrote->type))) return;
        TemporaryFacts pure(*this);
        auto t = wrote ? Term { true, VarBase(wrote), 0 } : TermOf(n);
        for (size_t r = 0; r < lanerecs.size(); r++) {
            auto &rec = lanerecs[r];
            auto x = LaneOf(rec, t);
            if (value) {
                x = LaneMeet(x, LaneOperand(rec, value));
            } else if (wrote && r < pre.size()) {
                // v op= rhs and v++: from v before it and the operand.
                auto a = Is<Assign>(n);
                auto op = !a ? (static_cast<IncDec *>(n)->op == T_INC ? T_PLUS : T_MINUS) : CompoundOp(a->op);
                LaneIv one;
                one.held = { true, 1, 1 };
                if ((op == T_PLUS || op == T_MINUS || op == T_MUL) && !(a && WritesVar(a->rhs, wrote)))
                    x = LaneMeet(x, LaneEval(op, pre[r], a ? LaneOperand(rec, a->rhs) : one));
            } else if (auto b = Is<Binary>(n); b && (b->op == T_PLUS || b->op == T_MINUS || b->op == T_MUL) &&
                                               Wide(OpType(b))) {
                x = LaneMeet(x, LaneEval(b->op, LaneOperand(rec, b->left), LaneOperand(rec, b->right)));
            } else if (auto id = Is<Ident>(n); id && id->vdef && !id->vdef->isvar) {
                // A `let` holds what its declaration gave it.
                x = LaneMeet(x, LaneRecorded(rec, id->vdef));
            }
            LaneStore(rec, key, LaneUnsigned(x, wrote ? wrote->type : LaneType(n)));
        }
    }

    // The 64-bit integer variables a simd loop's body or bounds name, each
    // with the base it has now; `inside` takes those the body declares
    // itself, which do not exist where the loop is entered.
    void LaneCandidates(Node *n, vector<pair<Node *, Base>> &out, set<VarDef *> &seen,
                        set<VarDef *> &inside) {
        if (!n) return;
        if (auto id = Is<Ident>(n)) {
            auto v = id->vdef;
            if (v && IntBaseVar(v) && Wide(v->type) && seen.insert(v).second)
                out.push_back({ n, VarBase(v) });
        } else if (auto vd = Is<VarDecl>(n)) {
            for (auto d : vd->defs) inside.insert(d);
        } else if (auto fl = Is<ForLoop>(n)) {
            inside.insert(fl->vdef);
            inside.insert(fl->idxdef);
        } else if (auto me = Is<MatchExpr>(n)) {
            for (auto &arm : me->arms) inside.insert(arm.binder);
        }
        n->Children([&](Node *ch) { LaneCandidates(ch, out, seen, inside); });
    }

    // Opens the record of simd loop f, whose body is about to be walked with
    // the loop's own facts in place: the variables in `candidates` the body left
    // alone, and the loop's counter, become what it may assume where the
    // facts do not bound them already.
    void OpenLanes(ForLoop *f, const vector<pair<Node *, Base>> &candidates, const set<VarDef *> &inside,
                   VarDef *counter) {
        auto &facts = ast.lanefacts[f];
        facts = Ast::LaneFacts {};
        LaneRec rec { &facts, {} };
        auto assume = [&](Node *expr, const Base &b) {
            if (rec.abases.size() >= 32) return;
            auto iv = BoundsOf(Term { true, b, 0 });
            if (iv.ok && iv.lo >= -LANEMAX && iv.hi < LANEMAX) return;
            facts.assumes.push_back({ expr, -LANEMAX, LANEMAX - 1 });
            rec.abases.push_back(b);
        };
        if (counter && IntBaseVar(counter) && Wide(counter->type)) assume(nullptr, VarBase(counter));
        for (auto &[id, b] : candidates) {
            auto v = Is<Ident>(id)->vdef;
            if (v != f->vdef && v != f->idxdef && !inside.count(v) && VarBase(v) == b) assume(id, b);
        }
        lanerecs.push_back(std::move(rec));
    }

    // Exact i64 product, refused when the result would leave the fact range.
    static bool MulIn(int64_t a, int64_t b, int64_t &r) {
        if (a >= CCAP || a <= -CCAP || b >= CCAP || b <= -CCAP) return false;
        if (a == 0 || b == 0) { r = 0; return true; }
        auto aa = a < 0 ? -a : a, bb = b < 0 ? -b : b;
        if (aa > CCAP / bb) return false;
        r = a * b;
        return true;
    }

    // The integer type binary operation b computes and wraps at (§6.2): its
    // operands', which the checker unified. b's own exprtype is the slot its
    // value lands in, which can be wider (an i8 sum stored into an i64).
    static TypeExpr *OpType(Binary *b) { return b->left->exprtype; }

    // An integer type the domain computes at: each of its values is the i64
    // the facts state, which a u64 above i64.max or a varint is not.
    static bool MachineInt(TypeExpr *t) {
        return t && t->kind == TY_INT && t->intstorage != IS_U64 && t->intstorage != IS_VARINT;
    }

    // A one-shot base carrying [lo, hi], for a value the operation computes
    // but the domain cannot relate to anything else. The interval is only
    // stated when the machine's own arithmetic agrees with it: §6.2 wraps at
    // the operation's width in release builds, so a result the facts place
    // outside that width is not the value the program computed.
    static bool FitsType(TypeExpr *t, int64_t lo, int64_t hi) {
        if (!MachineInt(t)) return false;
        auto [tlo, thi] = IntRange(t->intstorage);
        return lo >= tlo && hi <= thi;
    }

    Term IvalTerm(TypeExpr *t, int64_t lo, int64_t hi) {
        if (!FitsType(t, lo, hi)) return {};
        auto m = TmpBase();
        tmpival[m.id] = { lo, hi };
        return Term { true, m, 0 };
    }

    // `a * b` from the operands' constant bounds: the four corner products
    // bracket the result whatever the signs, so a negative counter is handled
    // by the same rule as a nonnegative one.
    Term MulTerm(Binary *b) {
        if (mode == M_KILLS) return {};
        auto t = OpType(b);
        if (!MachineInt(t)) return {};
        auto lt = TermOf(b->left), rt = TermOf(b->right);
        if (!lt.ok || !rt.ok) return {};
        if (auto c = FoldedTerm(T_MUL, t, lt, rt); c.ok) return c;
        if (rt.b.kind == BK_ZERO && rt.off >= 1) return ScaledTerm(t, lt, rt.off);
        if (lt.b.kind == BK_ZERO && lt.off >= 1) return ScaledTerm(t, rt, lt.off);
        auto li = BoundsOf(lt), ri = BoundsOf(rt);
        if (!li.ok || !ri.ok) return {};
        int64_t c[4];
        if (!MulIn(li.lo, ri.lo, c[0]) || !MulIn(li.lo, ri.hi, c[1]) ||
            !MulIn(li.hi, ri.lo, c[2]) || !MulIn(li.hi, ri.hi, c[3]))
            return {};
        auto lo = c[0], hi = c[0];
        for (auto i = 1; i < 4; i++) {
            lo = std::min(lo, c[i]);
            hi = std::max(hi, c[i]);
        }
        return IvalTerm(t, lo, hi);
    }

    // `a + b` / `a - b` where neither side is a constant, so the difference
    // domain has no term for it: the intervals add. Both ends came out of
    // BoundsOf inside CCAP, so the sum cannot overflow the i64 the facts are
    // computed in.
    Term IvalSumTerm(Binary *b, const Term &lt, const Term &rt) {
        if (mode == M_KILLS) return {};
        auto li = BoundsOf(lt), ri = BoundsOf(rt);
        if (!li.ok || !ri.ok) return {};
        auto minus = b->op == T_MINUS;
        auto lo = minus ? li.lo - ri.hi : li.lo + ri.lo;
        auto hi = minus ? li.hi - ri.lo : li.hi + ri.hi;
        if (lo < -CCAP || hi > CCAP) return {};
        auto s = IvalTerm(OpType(b), lo, hi);
        if (!s.ok) return {};
        // Against an operand whose partner varies little, the result is that
        // operand plus a small range: `i * 4 + b` for b in 0..3 stays within
        // three of `i * 4`, which a length of `n * 4` bounds. The partner
        // lies in [plo, phi] (negated for a subtrahend).
        auto near = [&](const Term &x, int64_t plo, int64_t phi) {
            if (!SmallOff(plo) || !SmallOff(phi) || !SmallOff(phi - plo)) return;
            AddFactB(s.b, x.b, SatAdd(x.off, phi));               // s <= x + phi.
            AddFactB(x.b, s.b, SatSub(0, SatAdd(x.off, plo)));    // x + plo <= s.
        };
        if (minus) {
            near(lt, -ri.hi, -ri.lo);
        } else {
            near(lt, ri.lo, ri.hi);
            near(rt, li.lo, li.hi);
        }
        return s;
    }

    // `x + d` at a width below 64 bits, d a constant. §6.2 wraps there in
    // release builds, so x + d is the result only where the facts show it
    // fits the type. A wrap moves the result by 2^N against the sign of d (x
    // lies in the type and |d| < 2^N, so it wraps at most once), which keeps
    // one side of the relation either way: the u32 `e + 1` of an index of a
    // is at most e + 1, so `upto a` holds it, wrapped or not (§3.11). The
    // other side needs x + d within the type on the side d moves towards,
    // stated of x's base: that may be an i64 the term only shifts, as a
    // narrowing cast's is (CastTerm), so x's own type says nothing of it.
    Term NarrowStepTerm(TypeExpr *t, const Term &x, int64_t d) {
        if (mode == M_KILLS || !CmpAdmissible(x)) return {};
        auto [lo, hi] = IntRange(t->intstorage);
        if (d <= lo - hi - 1 || d >= hi - lo + 1) return {};
        auto off = SatAdd(x.off, d);
        if (!SmallOff(off)) return {};
        auto s = IvalTerm(t, lo, hi);
        if (!s.ok) return {};
        auto fits = d >= 0 ? Query(x.b, Zero(), SatSub(hi, off))
                           : Query(Zero(), x.b, SatSub(off, lo));
        if (d >= 0 || fits) AddFactB(s.b, x.b, off);              // s <= x + d.
        if (d <= 0 || fits) AddFactB(x.b, s.b, SatSub(0, off));   // x + d <= s.
        return s;
    }

    // ------------------------------------------------------------------
    // Scaled and quotient bases (Lin).

    static Base TmpB(int id) { return Base { BK_TMP, id, 0 }; }
    static constexpr size_t MAXLINS = 16;

    Lin *LinOf(const Base &b) {
        if (b.kind != BK_TMP) return nullptr;
        for (auto &l : flow.lins) if (l.tmp == b.id) return &l;
        return nullptr;
    }

    // Whether a quotient's operand term is the value the machine shifted.
    // A sum with a positive offset is, once the quotient is known to be
    // nonnegative: the i64 sum could only have wrapped to a value near
    // -2^63, which every shift short of 63 leaves negative.
    bool LinExact(Lin &l) {
        if (!l.exact && l.quot && l.x.off > 0 && Query(Zero(), TmpB(l.tmp), 0)) l.exact = true;
        return l.exact;
    }

    // Records l, making room by dropping one no fact names any more.
    void AddLin(const Lin &l) {
        auto &ls = flow.lins;
        if (ls.size() >= MAXLINS) {
            size_t drop = 0;
            for (size_t i = 0; i < ls.size(); i++)
                if (!Mentioned(TmpB(ls[i].tmp))) { drop = i; break; }
            ls.erase(ls.begin() + drop);
        }
        ls.push_back(l);
    }

    // States what the operands of a new Lin base and of each earlier one
    // with the same m show about the two bases, then records the new one:
    // `x <= y + c` gives `x * m <= y * m + c * m`, and for floor quotients
    // `x / m <= y / m + ceil(c / m)`. Only bases some fact names are worth
    // relating; the others can no longer meet a length or a bound.
    void LinRelate(Lin l) {
        RelateLin(l);
        l.cond = readingcond;
        AddLin(l);
    }

    void RelateLin(Lin l) {
        small_vector<Base, 4> to;
        small_vector<int, 4> who;
        if (LinExact(l))
            for (size_t i = 0; i < flow.lins.size(); i++) {
                auto &e = flow.lins[i];
                if (e.tmp != l.tmp && e.m == l.m && e.quot == l.quot &&
                    Mentioned(TmpB(e.tmp)) && LinExact(e)) {
                    to.push_back(e.x.b);
                    who.push_back((int)i);
                }
            }
        if (!to.empty()) {
            auto fwd = DistsFrom(l.x.b, to), bwd = DistsFrom(l.x.b, to, true);
            // From `xb <= yb + d` and the operands' offsets, the bound
            // between the Lin bases.
            auto scaled = [&](int64_t d, int64_t xoff, int64_t yoff) -> int64_t {
                if (d == INF) return INF;
                auto c = SatAdd(d, SatSub(xoff, yoff));
                if (c == INF || c <= -CCAP || c >= CCAP) return INF;
                if (l.quot) return c >= 0 ? (c + l.m - 1) / l.m : -((-c) / l.m);
                int64_t r;
                return MulIn(c, l.m, r) ? r : INF;
            };
            for (size_t k = 0; k < to.size(); k++) {
                auto &e = flow.lins[who[k]];
                auto c1 = scaled(fwd[k], l.x.off, e.x.off);
                if (c1 != INF) AddFactB(TmpB(l.tmp), TmpB(e.tmp), c1);
                auto c2 = scaled(bwd[k], e.x.off, l.x.off);
                if (c2 != INF) AddFactB(TmpB(e.tmp), TmpB(l.tmp), c2);
            }
        }
    }

    // A later use of a Lin base that a condition made (Lin::cond): states what
    // is known by now of l's operand, as a base made here would have. The use
    // is t, on l's base, with the constant bounds iv.
    void Restate(const Lin &l, const Term &t, const Ival &iv) {
        if (iv.ok) {
            AddFactB(Zero(), t.b, SatSub(t.off, iv.lo));
            AddFactB(t.b, Zero(), SatSub(iv.hi, t.off));
        }
        RelateLin(l);
    }

    // `x * m` for a constant m >= 1, where x's bounds show the product fits
    // its type: the base of an earlier multiple of the same operand base,
    // offset by m times the operands' difference (so `4 * i` and
    // `4 * i + 4` share one), or a new base related to the earlier ones.
    Term ScaledTerm(TypeExpr *t, const Term &x, int64_t m) {
        auto xi = BoundsOf(x);
        int64_t lo, hi;
        if (!xi.ok || !MulIn(xi.lo, m, lo) || !MulIn(xi.hi, m, hi) || !FitsType(t, lo, hi))
            return {};
        if (x.b.kind == BK_ZERO) return IvalTerm(t, lo, hi);
        if (m == 1) return x;
        for (auto &e : flow.lins) {
            int64_t d;
            if (!e.quot && e.m == m && e.x.b == x.b && MulIn(x.off - e.x.off, m, d) && SmallOff(d)) {
                auto r = Term { true, TmpB(e.tmp), d };
                if (e.cond) {
                    if (xi.lo >= 0) AddFactB(x.b, r.b, SatSub(d, x.off));
                    Restate(e, r, Ival { true, lo, hi });
                }
                return r;
            }
        }
        auto r = IvalTerm(t, lo, hi);
        if (xi.lo >= 0) AddFactB(x.b, r.b, SatSub(0, x.off));   // x <= x * m.
        LinRelate(Lin { r.b.id, x, m, false, true });
        return r;
    }

    // `x << k` for a constant count, masked to the operation's width (§6.2):
    // x times 2^k.
    Term ShlTerm(Binary *b) {
        if (mode == M_KILLS) return {};
        auto t = OpType(b);
        if (!MachineInt(t)) return {};
        auto kt = TermOf(b->right);
        if (!kt.ok || kt.b.kind != BK_ZERO) return {};
        auto k = kt.off & (IntBits(t->intstorage) - 1);
        if (k >= 60) return {};
        auto xt = TermOf(b->left);
        if (!xt.ok) return {};
        if (auto c = FoldedTerm(T_SHL, t, xt, kt); c.ok) return c;
        return ScaledTerm(t, xt, int64_t(1) << k);
    }

    // A check or a length that bounds a floor quotient bounds its operand:
    // q <= U gives x <= U * m + m - 1, and q >= L gives x >= L * m. A sieve
    // gets the bound on n that its `i << 1` needs from `resize((n + 31) >> 5)`.
    void QuotBack(const Term &t) {
        if (!t.ok || mode == M_KILLS) return;
        auto l = LinOf(t.b);
        if (!l || !l->quot || !LinExact(*l)) return;
        auto x = l->x;
        auto m = l->m;
        auto up = Dist(t.b, Zero()), dn = Dist(Zero(), t.b);
        int64_t v;
        if (up != INF && up < CCAP && MulIn(SatAdd(up, 1), m, v))
            AddFactB(x.b, Zero(), SatSub(SatSub(v, 1), x.off));
        if (dn != INF && dn > -CCAP && MulIn(SatSub(0, dn), m, v))
            AddFactB(Zero(), x.b, SatSub(x.off, v));
    }

    // ------------------------------------------------------------------
    // Term extraction: a machine integer expression as base + offset. Offset
    // arithmetic is accepted at i64 only (narrower widths wrap below the
    // 64-bit math the facts are stated in; NarrowStepTerm relates those).

    Term LenTermOf(Node *obj) {
        auto t = obj->exprtype;
        if (t && t->kind == TY_REF) t = t->ref->sub;
        if (t && t->kind == TY_ARRAY && t->arr->akind == A_FIXED && t->arr->size >= 0)
            return Term { true, Zero(), t->arr->size };
        if (auto id = Is<Ident>(obj))
            if (auto p = PassedFor(id->vdef)) return p->len;
        if (auto c = Is<Call>(obj)) return CallResult(c, 0);
        if (auto n = DeclLen(obj); n >= 0) return Term { true, Zero(), n };
        auto pid = PlaceOf(obj);
        if (pid >= 0) return Term { true, LenBase(pid), 0 };
        return Term {};
    }

    // An expression with a state-changing later operand cannot be rebuilt
    // from the operands' current names: earlier values were already read.
    set<Node *> effectfulterms;

    // The constant x, where t holds it.
    static Term ConstTerm(TypeExpr *t, int64_t x) {
        if (x >= CCAP || x <= -CCAP || !MachineInt(t)) return {};
        if (auto [lo, hi] = IntRange(t->intstorage); x < lo || x > hi) return {};
        return Term { true, Zero(), x };
    }

    // a op b for two constants, as the machine computes it at type t.
    static Term FoldedTerm(TType op, TypeExpr *t, const Term &a, const Term &b) {
        if (!a.ok || !b.ok || a.b.kind != BK_ZERO || b.b.kind != BK_ZERO ||
            !ConstTerm(t, a.off).ok || !ConstTerm(t, b.off).ok)
            return {};
        int64_t r;
        return FoldIntOp(op, a.off, b.off, t->intstorage, r) ? ConstTerm(t, r) : Term {};
    }

    Term TermOf(Node *n) {
        if (!n || effectfulterms.count(n)) return {};
        if (auto i = Is<IntLit>(n)) {
            if (i->uns || i->val >= CCAP || i->val <= -CCAP) return {};
            return Term { true, Zero(), i->val };
        }
        // As written, where the optimizer has not folded it: at -O0, and in
        // what a clause makes of a call's arguments.
        if (auto u = Is<Unary>(n); u && u->op == T_MINUS) {
            auto t = TermOf(u->child);
            if (!t.ok || t.b.kind != BK_ZERO || t.off <= -CCAP) return {};
            // Negation runs at the operand's width before any widening (§6.1).
            return ConstTerm(u->child->exprtype, -t.off);
        }
        if (auto id = Is<Ident>(n)) {
            if (id->genericint) return ConstTerm(n->exprtype, *id->genericint);
            if (auto p = PassedFor(id->vdef)) return p->val;
            if (auto v = id->vdef; KnownGlobalInt(v))
                return ConstTerm(n->exprtype, v->constval);
            if (IsIndexOpt(id->vdef ? id->vdef->type : nullptr) && IsIndexT(n->exprtype) &&
                !IsIndexOpt(n->exprtype))
                return Derived(n, [&] { return NarrowedIndexTerm(id); });
            if (!IntBaseVar(id->vdef)) return {};
            // A named ~c reads as a nonnegative mask at an unsigned
            // use, while the variable itself holds a negative i64.
            if (id->vdef->constnot && n->exprtype && n->exprtype->kind == TY_INT &&
                IsUnsigned(n->exprtype->intstorage))
                return Derived(n, [&] { return TypeRangeTerm(n->exprtype); });
            return Term { true, VarBase(id->vdef), 0 };
        }
        if (auto d = Is<Dot>(n); d && d->member == B_LEN) return LenTermOf(d->obj);
        if (auto b = Is<Binary>(n); b && (b->op == T_PLUS || b->op == T_MINUS)) {
            auto t = OpType(b);
            if (!t || t->kind != TY_INT || t->intstorage == IS_VARINT) return {};
            auto lt = TermOf(b->left), rt = TermOf(b->right);
            if (!lt.ok || !rt.ok) return {};
            if (b->op == T_PLUS && lt.b.kind == BK_ZERO) std::swap(lt, rt);
            if (t->intstorage == IS_U64) {
                if (rt.b.kind != BK_ZERO) return {};
                auto off = b->op == T_PLUS ? SatAdd(lt.off, rt.off) : SatSub(lt.off, rt.off);
                if (off == INF || (lt.b.kind != BK_ZERO && !SmallOff(off))) return {};
                return Derived(n, [&]() -> Term {
                    if (!NoWrap(lt, IS_U64)) return {};
                    Term res { true, lt.b, off };
                    if (!Query(Zero(), res.b, res.off) ||
                        !Query(res.b, Zero(), SatSub(CCAP - 1, res.off)))
                        return {};
                    return res;
                });
            }
            // Two moving operands: no difference term, but the intervals add.
            if (rt.b.kind != BK_ZERO)
                return Derived(n, [&] { return IvalSumTerm(b, lt, rt); });
            if (lt.b.kind == BK_ZERO) return FoldedTerm(b->op, t, lt, rt);
            if (t->intstorage != IS_I64)
                return Derived(n, [&] {
                    return NarrowStepTerm(t, lt, b->op == T_PLUS ? rt.off : SatSub(0, rt.off));
                });
            auto off = b->op == T_PLUS ? SatAdd(lt.off, rt.off) : SatSub(lt.off, rt.off);
            if (!SmallOff(off)) return {};
            return Term { true, lt.b, off };
        }
        if (auto b = Is<Binary>(n); b && b->op == T_MUL)
            return Derived(n, [&] { return MulTerm(b); });
        if (auto b = Is<Binary>(n); b && b->op == T_SHL)
            return Derived(n, [&] { return ShlTerm(b); });
        if (auto b = Is<Binary>(n); b && (b->op == T_MOD || b->op == T_BITAND))
            return Derived(n, [&] { return RangedOpTerm(b); });
        if (auto b = Is<Binary>(n); b && (b->op == T_DIV || b->op == T_SHR))
            return Derived(n, [&] { return QuotTerm(b); });
        if (auto ac = Is<AsCast>(n))
            return Derived(n, [&] {
                auto t = CastTerm(ac);
                return t.ok || passed ? t : IndexTypeTerm(ac->totype);
            });
        // A spliced-in call body (or a bare block) is its value expression.
        // Where that is no term (several returns), a value of an index type
        // still has what its type says, as the call's result did (below).
        if (auto ib = Is<InlineBlock>(n)) {
            auto t = BlockValueTerm(ib->body, ib->sf);
            if (t.ok || !IsIndexT(n->exprtype)) return t;
        } else if (auto bl = Is<Block>(n)) {
            auto t = BlockValueTerm(bl, nullptr);
            if (t.ok || !IsIndexT(n->exprtype)) return t;
        }
        if (auto c = Is<Call>(n))
            if (auto t = CallResult(c, 0); t.ok) return t;
        // A value read out of storage or returned by a call has no base, but
        // a narrow integer type still bounds it.
        if (Is<Index>(n) || Is<Dot>(n) || Is<Call>(n))
            return Derived(n, [&]() -> Term {
                if (IsIndexT(n->exprtype)) return IndexTypeTerm(n->exprtype);
                if (auto ix = Is<Index>(n)) {
                    auto iv = TableBounds(ix->obj);
                    if (iv.ok && FitsType(n->exprtype, iv.lo, iv.hi))
                        return IvalTerm(n->exprtype, iv.lo, iv.hi);
                }
                return TypeRangeTerm(n->exprtype);
            });
        // An if's value, as the join named it (IfExpr::BceWalk).
        if (Is<IfExpr>(n) && !IsIndexT(n->exprtype)) {
            auto it = mode == M_KILLS ? derived.end() : derived.find(n);
            return it != derived.end() && it->second.second == nextgen ? it->second.first : Term {};
        }
        // Any other value of an index or bound type: a branch's, a match's.
        if (IsIndexT(n->exprtype)) return Derived(n, [&] { return IndexTypeTerm(n->exprtype); });
        return {};
    }

    // A named constant may have read another after a write through a reference
    // (§4.4). The checker sees even the bodies RefuteAll does not walk.
    static bool ConstantHeld(VarDef *v) {
        for (auto d = v; d; d = d->constfrom) if (d->refwrite) return false;
        return true;
    }

    bool KnownGlobalInt(VarDef *v) const {
        return v && v->isglobal && v->constlit && !v->constflt && !v->constuns &&
               !v->constnot && !gaddr.count(v) && ConstantHeld(v);
    }

    // What an element of a `const` global array of integer literals can
    // hold: the hull of its elements, and of zero, which is what a global
    // holds until its initializer has run. The binding must be immutable
    // too: a var of const array type can be reassigned whole (§4.4).
    map<VarDef *, Ival> tableivals;
    Ival TableBounds(Node *obj) {
        auto id = Is<Ident>(obj);
        auto v = id ? id->vdef : nullptr;
        if (!v || !v->isglobal || v->isvar || !v->type || !v->type->cq) return {};
        auto memo = tableivals.find(v);
        if (memo != tableivals.end()) return memo->second;
        Ival r { true, 0, 0 };
        auto add = [&](Node *e) {
            auto neg = false;
            if (auto u = Is<Unary>(e); u && u->op == T_MINUS) {
                neg = true;
                e = u->child;
            }
            auto lit = Is<IntLit>(e);
            if (!lit || lit->val >= CCAP || lit->val <= -CCAP || (lit->uns && lit->val < 0)) {
                r.ok = false;
                return;
            }
            auto x = neg ? -lit->val : lit->val;
            r.lo = std::min(r.lo, x);
            r.hi = std::max(r.hi, x);
        };
        auto found = false;
        for (auto g : ast.globals)
            for (size_t k = 0; k < g->defs.size() && k < g->inits.size(); k++) {
                if (g->defs[k] != v) continue;
                found = true;
                auto al = Is<ArrayLit>(g->inits[k]);
                if (!al || al->capexpr) r.ok = false;
                else if (al->fillval) add(al->fillval);
                else for (auto e : al->elems) add(e);
            }
        if (!found) r.ok = false;
        tableivals[v] = r;
        return r;
    }

    // The storage range of a value of a sub-64-bit integer type (§6.2: every
    // operation computes at its type, so no such value lies outside it).
    Term TypeRangeTerm(TypeExpr *t) {
        if (mode == M_KILLS) return {};
        if (!t || t->kind != TY_INT || t->intstorage == IS_VARINT || IntBits(t->intstorage) >= 64)
            return {};
        auto [lo, hi] = IntRange(t->intstorage);
        return IvalTerm(t, lo, hi);
    }

    // The value a block produces: its trailing expression, or a final return
    // to the inlined function. Statements before it were already walked, so
    // their facts are in place; Derived's generation guard rejects the term
    // if anything was invalidated after the value was computed.
    Term BlockValueTerm(Block *b, SFunction *sf) {
        // A return to the inlined function anywhere else leaves the block
        // with a value of its own.
        if (sf) {
            auto last = !b->tail && !b->stmts.empty() ? Is<Return>(b->stmts.back()) : nullptr;
            for (auto st : b->stmts)
                if (st != last && ReturnsTo(st, sf)) return {};
            if (ReturnsTo(b->tail, sf)) return {};
            if (last) for (auto v : last->vals) if (ReturnsTo(v, sf)) return {};
        }
        // A deferred body runs after the value is read and may re-bind what
        // the term would name (Block::BceWalk applies its kills first).
        for (auto st : b->stmts) if (Is<Defer>(st)) return {};
        if (b->tail) return TermOf(b->tail);
        if (b->stmts.empty()) return {};
        auto r = Is<Return>(b->stmts.back());
        if (sf && r && r->target == sf && r->vals.size() == 1) return TermOf(r->vals[0]);
        return {};
    }

    // Memoizes a fact-emitting derivation per node. A repeat visit reuses the
    // recorded term only while no generation has advanced since: afterwards
    // the operands are no longer the ones that produced the value, and
    // re-deriving would attach the old value's bound to new operands.
    map<Node *, pair<Term, int>> derived;

    // Set while CondFacts reads a comparison's operands. One condition is read
    // on several flows (both branches, a loop's body and exit, a short-circuit
    // operand and what follows the join), but a derivation states what it
    // knows of its one-shot base in the flow it ran on only. On a flow that
    // knows nothing of the base, or has it from an earlier condition and not
    // what this use restates (Restate), the operand is derived again: it was
    // evaluated on that path too, and the generation guard still holds.
    bool readingcond = false;

    bool Stated(const Base &b) {
        if (b.kind != BK_TMP) return true;
        auto l = LinOf(b);
        return l ? !l->cond : Mentioned(b);
    }

    template<typename F> Term Derived(Node *n, F f) {
        if (mode == M_KILLS) return {};   // Never poison the memo from a havoc walk.
        auto it = derived.find(n);
        if (it != derived.end()) {
            auto &[t, gen] = it->second;
            if (gen != nextgen) return {};
            if (!readingcond || Stated(t.b)) return t;
        }
        auto t = f();
        derived[n] = { t, nextgen };
        if (derivedlog) derivedlog->push_back(n);
        return t;
    }

    // `a % b` and `a & b` bound their result by b (§6.2): a Euclidean
    // remainder lies in [0, |b|) whatever the dividend's sign, and a mask can
    // only pass bits the mask has. Both yield a fresh base carrying the
    // resulting facts.
    Term RangedOpTerm(Binary *b) {
        if (mode == M_KILLS) return {};
        auto t = OpType(b);
        if (!t || t->kind != TY_INT || t->intstorage == IS_VARINT) return {};
        auto rt = TermOf(b->right);
        if (rt.ok && rt.b.kind == BK_ZERO)
            if (auto k = FoldedTerm(b->op, t, TermOf(b->left), rt); k.ok) return k;
        if (b->op == T_BITAND &&
            !(rt.ok && NoWrap(rt, t->intstorage) && Query(Zero(), rt.b, rt.off))) {
            auto lt = TermOf(b->left);
            if (lt.ok && NoWrap(lt, t->intstorage) && Query(Zero(), lt.b, lt.off)) rt = lt;
        }
        if (!rt.ok || !CmpAdmissible(rt)) return {};
        if (b->op == T_MOD) {
            if (!NoWrap(rt, t->intstorage)) return {};
            if (t->intstorage == IS_U64 && !Query(Zero(), rt.b, rt.off)) return {};
            // A clause is read where it is not evaluated, so there the divisor
            // has to be known.
            if (passed && !Query(Zero(), rt.b, SatSub(rt.off, 1)) &&
                !Query(rt.b, Zero(), SatSub(-1, rt.off))) return {};
            auto m = TmpBase();
            AddFactB(Zero(), m, 0);   // Euclidean remainder is nonnegative.
            // A zero divisor aborts (§6.2), so a completed modulo has b != 0.
            // The upper bound is |b|, which is a term only when the divisor
            // is provably nonnegative or is a negative constant.
            if (Query(Zero(), rt.b, rt.off)) AddFactB(m, rt.b, SatSub(rt.off, 1));
            else if (rt.b.kind == BK_ZERO && rt.off < 0)
                AddFactB(m, Zero(), SatSub(SatSub(0, rt.off), 1));
            return Term { true, m, 0 };
        }
        if (NoWrap(rt, t->intstorage) && Query(Zero(), rt.b, rt.off)) {
            // A nonnegative mask clears the sign bit. A negative signed
            // mask can preserve it, so it proves neither this lower bound
            // nor the usual upper bound by itself; nor does a mask whose
            // term may have wrapped to a negative value.
            auto m = TmpBase();
            AddFactB(Zero(), m, 0);
            AddFactB(m, rt.b, rt.off);
            return Term { true, m, 0 };
        }
        return {};
    }

    // `x / k` for a constant k >= 1 and `x >> k` for a constant count, which
    // is masked to the operation's width (§6.2). The shift is monotone, so it
    // maps the dividend's constant bounds to the quotient's. For a dividend
    // the facts place at or above zero, truncating division and either shift
    // agree, the dividend's constant bounds carry over divided, and the
    // quotient lies in [0, x], below x once x >= 1 and the divisor is at
    // least 2. That bounds a halving index such as a heap's parent
    // `(i - 1) / 2` by its child. The relation needs x's term to be the value
    // the machine divides, not one that wrapped on the way.
    //
    // [0, x] also holds for any other shift count, and for a division by any
    // divisor the facts place at or above zero, unwrapped as well: a
    // completed division had one of at least 1 (§6.2).
    Term QuotTerm(Binary *b) {
        if (mode == M_KILLS) return {};
        auto t = OpType(b);
        if (!MachineInt(t)) return {};
        auto shift = b->op == T_SHR;
        auto xt = TermOf(b->left);
        if (!xt.ok) return {};
        auto nonneg = NoWrap(xt, t->intstorage) && Query(Zero(), xt.b, xt.off);
        auto kt = TermOf(b->right);
        if (!kt.ok || kt.b.kind != BK_ZERO) {
            if (!nonneg) return {};
            if (!shift && !(kt.ok && NoWrap(kt, t->intstorage) && Query(Zero(), kt.b, kt.off)))
                return {};
            auto q = TmpBase();
            AddFactB(Zero(), q, 0);
            AddFactB(q, xt.b, xt.off);
            return Term { true, q, 0 };
        }
        auto k = shift ? kt.off & (IntBits(t->intstorage) - 1) : kt.off;
        if (!shift && k < 1) return {};
        if (k == (shift ? 0 : 1)) return xt;
        auto iv = BoundsOf(xt);
        auto bounded = iv.ok && (shift || iv.lo >= 0);
        // As a floor quotient by m: a shift floors whatever the sign (§6.2),
        // a division where the dividend is nonnegative.
        auto m = shift ? (k < 60 ? int64_t(1) << k : 0) : k;
        auto lin = m >= 2 && m < CCAP && xt.b.kind != BK_ZERO && (shift || nonneg);
        if (!nonneg && !bounded && !lin) return {};
        auto exact = shift ? NoWrap(xt, t->intstorage) : nonneg;
        // The same dividend base again: the same quotient, or one whole steps
        // from it where both operands are exact.
        Term q;
        Ival qv;
        if (bounded) qv = shift ? Ival { true, iv.lo >> k, iv.hi >> k }
                                : Ival { true, iv.lo / k, iv.hi / k };
        if (lin)
            for (auto &e : flow.lins) {
                if (!e.quot || e.m != m || !(e.x.b == xt.b)) continue;
                auto d = xt.off - e.x.off;
                if (d == 0 || (exact && LinExact(e) && d % m == 0)) {
                    q = Term { true, TmpB(e.tmp), d / m };
                    if (!e.cond) return q;
                    Restate(e, q, qv);
                    break;
                }
            }
        auto fresh = !q.ok;
        if (fresh) q = Term { true, TmpBase(), 0 };
        if (fresh && qv.ok) tmpival[q.b.id] = { qv.lo, qv.hi };
        if (nonneg) {
            AddFactB(Zero(), q.b, q.off);
            auto below = (shift || k >= 2) && Query(Zero(), xt.b, SatSub(xt.off, 1));
            AddFactB(q.b, xt.b, SatSub(below ? SatSub(xt.off, 1) : xt.off, q.off));
        }
        if (lin && fresh) LinRelate(Lin { q.b.id, xt, m, true, exact });
        return q;
    }

    bool NonNegTerm(const Term &t) {
        return t.ok && CmpAdmissible(t) && Query(Zero(), t.b, t.off);
    }

    // Whether an integer expression is provably nonnegative: its term, or a
    // difference `a - b` the facts order (`b <= a`) with `b >= 0`, which
    // then lies in [0, a] and cannot have wrapped. Every term must be the
    // value the machine computed, not one a release build wrapped (§6.2).
    bool NonNeg(Node *n) {
        if (NonNegTerm(TermOf(n))) return true;
        auto b = Is<Binary>(n);
        if (!b || b->op != T_MINUS || effectfulterms.count(b)) return false;
        if (!MachineInt(OpType(b))) return false;
        auto lt = TermOf(b->left), rt = TermOf(b->right);
        return lt.ok && rt.ok && CmpAdmissible(lt) && CmpAdmissible(rt) &&
               Query(Zero(), rt.b, rt.off) && Query(rt.b, lt.b, lt.off - rt.off);
    }

    // A signed `/`, `%` or `>>` whose left operand is nonnegative, by a
    // divisor of at least 1, computes the same unsigned and can neither
    // divide by zero nor overflow: codegen emits it so (Binary::nonneg), and
    // the C compiler need not prove the sign itself.
    // An unsigned `/` or `%` needs only the divisor's half.
    void JudgeUnsigned(Binary *b) {
        if (mode != M_JUDGE || effectfulterms.count(b)) return;
        auto t = OpType(b);
        if (!t || t->kind != TY_INT || t->intstorage == IS_VARINT) return;
        auto uns = IsUnsigned(t->intstorage);
        if (b->op != T_SHR) {
            b->safediv = SafeDivision(b, b->op, t, b->left, b->right);
            if (!PosDivisor(b->right)) return;
        } else if (uns) return;
        b->nonneg = uns || NonNeg(b->left);
    }

    // Whether the integer division or remainder n of type t cannot abort: its
    // divisor is not 0, nor -1 where the dividend `x` may be the one i64 that
    // has no negation (§6.2).
    bool SafeDivision(Node *n, TType op, TypeExpr *t, Node *x, Node *by) {
        if (PosDivisor(by)) return true;
        auto ok = NonZero(by) && (op == T_MOD || op == T_MODEQ || t->intstorage != IS_I64 ||
                                  NeverIs(by, -1) || NonNeg(x));
        if (!ok) WhyMay(n, AB_DIVISION, [&] {
            auto zero = !NonZero(by);
            auto rt = TermOf(by);
            if (rt.ok && rt.b.kind == BK_ZERO)
                return zero ? string("the divisor is 0")
                            : cat("nothing shows ", SourceText(x), " >= 0, and i64.min has no quotient by -1");
            return cat("nothing shows ", SourceText(by),
                       zero ? " != 0" : " != -1, by which i64.min has no quotient");
        });
        return ok;
    }

    bool NeverIs(Node *n, int64_t val) {
        auto t = TermOf(n);
        return t.ok && CmpAdmissible(t) && Unequal(t, Term { true, Zero(), val });
    }

    bool NonZero(Node *n) { return NonZeroU64(n) || NeverIs(n, 0); }

    // Whether n is a u64 known not to be 0 that may have no term.
    bool NonZeroU64(Node *n) {
        if (auto lit = Is<IntLit>(n)) return lit->val != 0;
        auto id = Is<Ident>(n);
        if (!id) return false;
        if (auto p = PassedFor(id->vdef)) return p->nonzero;
        return FullU64(id->vdef) && flow.Excludes(VarBase(id->vdef), Zero(), 0);
    }

    // Whether v is a u64 that may be above i64.max, so that it has no term
    // (IntBaseVar), and that nothing but the writes the walk comes by can
    // change. Of these the flow holds one fact, an exclusion: that the value
    // is not 0.
    bool FullU64(VarDef *v) const {
        return v && v->type && v->type->kind == TY_INT && v->type->intstorage == IS_U64 &&
               !IsIndexT(v->type) && !IntBaseVar(v) && !wbad.count(v) && !v->captured &&
               !v->isglobal && !addrof.count(v);
    }

    void WriteFullU64(VarDef *v, Node *val) {
        auto nonzero = mode != M_KILLS && val && NonZero(val);
        BumpVar(v, false);
        if (nonzero) StateOutside(Term { true, VarBase(v), 0 }, Term { true, Zero(), 0 },
                                  Term { true, Zero(), 0 });
    }

    // The operand that is not 0 where the comparison b of two u64s comes out
    // as `truth`. `only` is whether that is all it says.
    static Node *NonZeroBy(Binary *b, bool truth, bool &only) {
        auto u64 = [](Node *n) {
            auto t = n->exprtype;
            return t && t->kind == TY_INT && t->intstorage == IS_U64;
        };
        auto x = b->left, y = b->right;
        if (!u64(x) || !u64(y)) return nullptr;
        auto op = truth ? b->op : Negated(b->op);
        if (op == T_GT || op == T_GTEQ || (op == T_NEQ && Is<IntLit>(x))) std::swap(x, y);
        auto lit = Is<IntLit>(op == T_NEQ ? y : x);
        switch (op) {
            case T_NEQ:
                only = true;
                return lit && !lit->val ? x : nullptr;
            case T_LT: case T_GT:       // x < y.
                only = lit && !lit->val;
                return y;
            case T_LTEQ: case T_GTEQ:   // x <= y.
                only = lit && lit->val == 1;
                return lit && lit->val ? y : nullptr;
            default:
                return nullptr;
        }
    }

    // Whether the divisor n is at least 1.
    bool PosDivisor(Node *n) {
        auto rt = TermOf(n);
        return rt.ok && CmpAdmissible(rt) && Query(Zero(), rt.b, SatSub(rt.off, 1));
    }

    // A numeric cast whose value is inside the target's range is the
    // identity, so it carries its operand's term across (§6.3). Each side is
    // checked only where the source type does not already guarantee it.
    Term CastTerm(AsCast *ac) {
        if (mode == M_KILLS) return {};
        auto tt = ac->totype, st = ac->child->exprtype;
        if (!tt || tt->kind != TY_INT || tt->intstorage == IS_VARINT) return {};
        if (!st || st->kind != TY_INT || st->intstorage == IS_VARINT) return {};
        auto ct = TermOf(ac->child);
        if (!ct.ok || !NoWrap(ct, st->intstorage)) return {};
        // Every u64 term the analysis produces is a proven-in-range value,
        // so IntRange's [0, i64.max] is the window that matters for one.
        auto [slo, shi] = IntRange(st->intstorage);
        auto [tlo, thi] = IntRange(tt->intstorage);
        if (slo < tlo && !Query(Zero(), ct.b, SatSub(ct.off, tlo))) return {};
        if (shi > thi && !Query(ct.b, Zero(), SatSub(thi, ct.off))) return {};
        return ct;
    }

    // A term usable as a comparison side: the machine comparison then equals
    // the mathematical one. A constant, a bare base and len+small-const
    // (len <= 2^48) are exact; any other base plus an offset only where the
    // facts show the i64 addition that formed it cannot have wrapped (offsets
    // on a moving base are only ever formed at i64, see TermOf).
    bool CmpAdmissible(const Term &t) {
        if (!t.ok || t.off <= -CCAP || t.off >= CCAP) return false;
        if (t.b.kind == BK_ZERO || t.b.kind == BK_LEN || t.off == 0) return true;
        return NoWrap(t, IS_I64);
    }

    // ------------------------------------------------------------------
    // Kills.

    // M_REFUTE judges the code as written, before optimization (RefuteAll).
    enum Mode { M_KILLS, M_RECORD, M_JUDGE, M_REFUTE };
    Mode mode = M_JUDGE;
    set<int> *ksum = nullptr;          // Killscan summary: bumped place ids...
    set<int> *shsum = nullptr;         // ...those a non-growing bump can hit...
    set<int> *rbsum = nullptr;         // ...those a rebind of their root bumps...
    set<VarDef *> *vksum = nullptr;    // ...and re-bound/killed variables.
    bool anybump = false;
    // While HasKillEffects runs: the variables its node declares, whose
    // bumps change nothing a comparison outside could have read.
    set<VarDef *> *freshvars = nullptr;
    int loopdepth = 0;          // Inside a loop body or function-value body.

    // A kills-only walk with the summary sinks redirected: the flow it
    // runs over is discarded, and the mode, the sinks and the bump flag
    // are restored when the scope ends.
    struct KillsScope {
        BCE &b;
        Flow flow;
        Mode mode;
        bool anybump;
        set<int> *ksum, *shsum, *rbsum;
        set<VarDef *> *vksum;
        KillsScope(BCE &b, set<int> *ks = nullptr, set<int> *sh = nullptr,
                   set<VarDef *> *vks = nullptr, set<int> *rb = nullptr)
            : b(b), flow(b.flow), mode(b.mode), anybump(b.anybump), ksum(b.ksum),
              shsum(b.shsum), rbsum(b.rbsum), vksum(b.vksum) {
            b.ksum = ks;
            b.shsum = sh;
            b.rbsum = rb;
            b.vksum = vks;
            b.anybump = false;
            b.mode = M_KILLS;
        }
        ~KillsScope() {
            b.flow = std::move(flow);
            b.mode = mode;
            b.anybump = anybump;
            b.ksum = ksum;
            b.shsum = shsum;
            b.rbsum = rbsum;
            b.vksum = vksum;
        }
    };

    // A bump that bridges states how the new value compares to the old one, but
    // only where a fact is about the old one. That adds nothing to what always
    // holds of v otherwise, and v may not exist there yet: a loop's kills are
    // applied ahead of its body, and `0 <= v` with `v < len(P)` for a v that
    // never was would give P an element.
    void BumpVar(VarDef *v, bool bridge = true) {
        if (!freshvars || !freshvars->count(v)) anybump = true;
        auto old = VarBase(v);
        flow.vgen.Set(VarId(v), ++nextgen);
        Changed();
        if (vksum) vksum->insert(v);
        if (!bridge) return;
        auto it = mono.find(v);
        if (it == mono.end() || !Mentioned(old)) return;
        if (it->second > 0) AddFactB(old, VarBase(v), 0);   // old <= new.
        else AddFactB(VarBase(v), old, 0);                  // new <= old.
    }

    bool Mentioned(const Base &b) {
        for (auto &f : flow.facts) if (f.l == b || f.r == b) return true;
        return false;
    }

    // A rebind is told apart from a shrink: the invariants survive it
    // where a write restates them after it (LeLenHolds).
    void BumpPlace(int pid, int dir, bool rebind = false) {   // dir: +1 grow, -1 shrink, 0 unknown.
        if (!freshvars || !freshvars->count(places[pid].rootv)) anybump = true;
        auto old = LenBase(pid);
        flow.pgen.Set(pid, ++nextgen);
        Changed();
        if (ksum) ksum->insert(pid);
        if (rebind && rbsum) rbsum->insert(pid);
        else if (shsum && dir <= 0) shsum->insert(pid);
        // The direction carries the facts about the old length over to the
        // new one. With none to carry it is left out: a growth of storage
        // that may be anything bumps every place in the program, and their
        // facts would crowd the ones this body has out of the table.
        if (!dir || !Mentioned(old)) return;
        if (dir > 0) AddFactB(old, LenBase(pid), 0);
        else AddFactB(LenBase(pid), old, 0);
    }

    // A length mutation with an exactly known delta: push (+1), or append of
    // a constant-length source. Only meaningful for a single execution, so
    // kills-mode walks, which are what collect summaries, fall back to the
    // directional bump.
    void ExactLenStep(int pid, int64_t delta) {
        if (mode == M_KILLS) {
            BumpPlace(pid, delta >= 0 ? 1 : -1);
            return;
        }
        auto old = LenBase(pid);
        flow.pgen.Set(pid, ++nextgen);
        Changed();
        auto nw = LenBase(pid);
        AddFactB(nw, old, delta);            // new <= old + delta.
        AddFactB(old, nw, SatSub(0, delta)); // old <= new - delta.
    }

    // The new length equals term t (clear, resize, a fresh array literal).
    void ExactLenIs(int pid, const Term &t) {
        if (mode == M_KILLS || !t.ok) return;
        auto lb = LenBase(pid);
        AddFactB(lb, t.b, t.off);
        AddFactB(t.b, lb, SatSub(0, t.off));
        QuotBack(t);
    }

    // Could place P name the same array as a write whose target is the exact
    // place recvpid (>= 0), storage owned by tu (tk == UK_OWNED), or unknown
    // storage (tk == UK_OPAQUE)? chainroot additionally hits everything whose
    // access path starts at that variable (the path itself was overwritten).
    bool AffectedByWrite(int ppid, int recvpid, int tk, VarDef *tu, VarDef *chainroot) {
        auto &P = places[ppid];
        if (P.ultkind == UK_STATIC) return false;
        if (chainroot && P.rootv == chainroot) return true;
        if (recvpid >= 0) {
            if (ppid == recvpid) return true;
            auto &R = places[recvpid];
            if (R.ultkind == UK_OWNED) {
                if (P.ultkind == UK_OWNED && P.ultv == R.ultv)
                    return P.refcrossed || R.refcrossed;   // Distinct plain paths are distinct arrays.
                return P.ultkind == UK_OPAQUE && Reach(R.ultv) && !HandedApart(P, R.ultv);
            }
            return Reach(P.rootv) || (P.ultkind == UK_OWNED ? Reach(P.ultv) : true);
        }
        if (tk == UK_OWNED) {
            if (P.rootv == tu) return true;
            if (P.ultkind == UK_OWNED && P.ultv == tu) return true;
            return P.ultkind == UK_OPAQUE && Reach(tu) && !HandedApart(P, tu);
        }
        return Reach(P.rootv) || (P.ultkind == UK_OWNED ? Reach(P.ultv) : true);
    }

    // Whether two array (or element) types are surely different types: an
    // array is of one type, so places of two such are different arrays,
    // whatever reference reaches either.
    static bool DistinctTypes(TypeExpr *a, TypeExpr *b) {
        if (!a || !b) return false;
        if (a->kind != b->kind) return true;
        switch (a->kind) {
            case TY_INT:
                return a->intstorage != b->intstorage || !SameIndexT(a->ix, b->ix);
            case TY_FLT: return a->fltstorage != b->fltstorage;
            case TY_STRUCT: return a->struc->st != b->struc->st;
            case TY_ENUM: return a->enu->en != b->enu->en;
            case TY_ARRAY:
                return a->arr->akind != b->arr->akind || DistinctTypes(a->arr->sub, b->arr->sub);
            case TY_SLICE: return DistinctTypes(a->sub, b->sub);
            case TY_REF: return DistinctTypes(a->ref->sub, b->ref->sub);
            default: return false;
        }
    }

    // If `pid` is an immutable array reference bound directly to another
    // array variable (`let xs = &slots`), that target array's own place.
    int BoundArrPlace(int pid) {
        if (pid < 0 || !places[pid].path.empty()) return -1;
        auto root = places[pid].rootv;
        for (auto guard = 0; guard < 16; guard++) {
            auto it = boundarr.find(root);
            if (it == boundarr.end()) break;
            root = it->second;
        }
        if (root == places[pid].rootv) return -1;
        auto upid = PlaceOfVar(root);
        return upid != pid ? upid : -1;
    }

    // Kills for a grow/shrink builtin; the receiver itself gets the exact
    // delta when one is known, possible aliases the directional bump. `alloc`
    // is a pool's allocation. Returns the receiver's place id (or -1).
    int GrowShrinkKill(Node *recv, int dir, int64_t exact = INT64_MIN, bool alloc = false) {
        if (recv) NoteStorage(ExprTarget(recv), dir > 0);
        auto failidx = false, crossed = false;
        auto pid = recv ? PlaceOf(recv, &failidx, &crossed) : -1;
        auto upid = exact > 0 ? BoundArrPlace(pid) : -1;
        auto rt = recv ? recv->exprtype : nullptr;
        if (rt && rt->kind == TY_REF) rt = rt->ref->sub;
        if (rt && rt->kind != TY_ARRAY) rt = nullptr;
        // A receiver reached through an element (a[i].f.push(...)) is an
        // element-interior array, which only references into the element
        // measure -- unless a reference read on the way led out of the
        // element, to whatever reachable array it points at.
        if (pid < 0 && failidx && !crossed) {
            ElementLvalKill(recv);
        } else {
            for (size_t i = 0; i < places.size(); i++) {
                if (!places[i].lenmut) continue;
                if ((int)i != pid && DistinctTypes(places[i].arr, rt)) continue;
                if (!AffectedByWrite((int)i, pid, UK_OPAQUE, nullptr, nullptr)) continue;
                if (((int)i == pid || (int)i == upid) && exact != INT64_MIN) ExactLenStep((int)i, exact);
                else BumpPlace((int)i, dir);
            }
        }
        // A limited array grows into slots that a reference kept across an
        // earlier shrink may still name (§5.3), and a pool allocates slots it
        // freed (§5.4). A length held there may change, and a reference
        // held there may lead to a different array altogether.
        if (rt && (alloc || (dir >= 0 && rt->arr->akind == A_LIMITED))) {
            auto [k, u] = ChainUlt(recv);
            if (HoldsLen(rt->arr->sub)) ElementWriteKill(k, u);
            if (HoldsRef(rt->arr->sub)) RefSlotWriteKill(k, u, nullptr);
        }
        return pid;
    }

    // `grow`: the write only makes arrays there longer.
    void StorageWriteKill(int tk, VarDef *tu, VarDef *chainroot, TypeExpr *only = nullptr,
                          bool grow = false) {
        NoteStorage(UltTarget(tk, tu), grow);
        for (size_t i = 0; i < places.size(); i++)
            if (!OtherArray((int)i, only) && AffectedByWrite((int)i, -1, tk, tu, chainroot))
                WriteBump((int)i, grow);
    }

    // Place i lies in storage written, or in which arrays only grow, which
    // no slice's length does.
    void WriteBump(int i, bool grow) {
        if (!grow) BumpPlace(i, 0);
        else if (places[i].lenmut) BumpPlace(i, 1);
    }

    // Whether place i is surely not an array of type `only`, the one a write
    // can change (null: any).
    bool OtherArray(int i, TypeExpr *only) {
        return only && places[i].arr && DistinctTypes(places[i].arr, only);
    }

    // A slice stored into a slot: a slice variable, a field or element in
    // storage tu owns (tk == UK_OWNED), or a slot unknown here. Whatever
    // names the slot measures the new slice -- the variable, and every
    // reference to it -- while the arrays the slices view keep their
    // lengths.
    void SlotWriteKill(int tk, VarDef *tu) {
        if (tk == UK_STATIC) return;   // Static data is never writable.
        NoteStorage(UltTarget(tk, tu));
        for (size_t i = 0; i < places.size(); i++)
            if (places[i].slice && AffectedByWrite((int)i, -1, tk, tu, nullptr))
                BumpPlace((int)i, 0);
    }

    void RebindKill(VarDef *root) {
        NoteStorage(OwnerTarget(root));
        for (size_t i = 0; i < places.size(); i++)
            if (places[i].rootv == root) BumpPlace((int)i, 0, true);
        // What a variable was placed below no longer bounds it here.
        erase_if(flow.lestated, [&](int id) {
            auto it = lelen.find(varof[id]);
            if (it == lelen.end()) return false;
            for (auto [pid, c] : it->second)
                if (places[pid].rootv == root) return true;
            return false;
        });
        Changed();
    }

    // A reference stored into a field or element slot, in storage tu owns
    // (tk == UK_OWNED) or storage unknown here: whatever is read through the
    // slot, under any name, is a place whose path reads a stored reference.
    void RefSlotWriteKill(int tk, VarDef *tu, VarDef *chainroot) {
        if (tk == UK_STATIC) return;   // Static data is never writable.
        NoteStorage(UltTarget(tk, tu));
        for (size_t i = 0; i < places.size(); i++)
            if (places[i].readsref && AffectedByWrite((int)i, -1, tk, tu, chainroot))
                BumpPlace((int)i, 0);
    }

    // The blanket kill for a call whose effects are unknown.
    void KillByCall() {
        StorageWriteKill(UK_OPAQUE, nullptr, nullptr);
        OpaqueIntWriteKill();
    }

    // Rendering calls can reach an argument's nested values without an
    // explicit reference node. Until those paths have ordinary call-site
    // mappings, conservatively invalidate their facts between arguments.
    void KillRendering() {
        NoteStorage({ TG_OPAQUE });
        NoteInt({ TG_OPAQUE });
        for (size_t i = 0; i < places.size(); i++) BumpPlace((int)i, 0);
        for (auto v : intvars) BumpVar(v);
    }

    // A coroutine's yield (§7.16): any other code runs before
    // the body continues, and every variable it goes on with is loaded back
    // out of a frame that anything may have written meanwhile: its owner, a
    // resume of it from inside its own body, bytes read into it. No fact
    // crosses it, a monotone variable's included.
    void KillSuspension() {
        NoteStorage({ TG_OPAQUE });
        NoteInt({ TG_OPAQUE });
        for (size_t i = 0; i < places.size(); i++) BumpPlace((int)i, 0);
        for (auto v : intvars) BumpVar(v, false);
    }

    // ------------------------------------------------------------------
    // Effects: where a write lands, as the caller of this body sees it.

    enum TargetKind { TG_NONE, TG_OWN, TG_VAR, TG_CLASS, TG_OPAQUE };
    struct Target { TargetKind kind = TG_OPAQUE; VarDef *v = nullptr; };

    // Storage owned by variable v: this body's own variables are its
    // business, anything else is a global or a captured outer local.
    Target OwnerTarget(VarDef *v) {
        if (!v) return { TG_OPAQUE };
        if (v->isglobal || !ownvars.count(v)) return { TG_VAR, v };
        return { TG_OWN, v };
    }

    // Storage as UltOf classifies it: static data is nothing to report, a
    // synthetic class root stands for whatever its arguments name, and a
    // missing root is storage unknown here.
    Target UltTarget(int k, VarDef *u) {
        if (k == UK_STATIC) return { TG_NONE };
        if (k == UK_OWNED) return OwnerTarget(u);
        return u ? Target { TG_CLASS, u } : Target { TG_OPAQUE };
    }

    // A receiver or lvalue chain, followed down through fields and elements
    // to its root variable -- unless a stored reference is read on the way
    // (a reference-typed field or element), whose pointee is unknown -- and
    // classified as UltOf does. The chain's head counts as read too, except
    // for `slot`: the location itself, which a rebind or a slice stored into
    // it writes, rather than what it points at.
    pair<int, VarDef *> ChainUlt(Node *n, bool slot = false) {
        for (auto cur = n;;) {
            if (auto id = Is<Ident>(cur)) {
                if (!id->vdef) return { UK_OPAQUE, nullptr };
                return UltOf(id->vdef, slot && cur == n);
            }
            Node *obj = nullptr;
            if (auto d = Is<Dot>(cur)) obj = d->obj;
            else if (auto ix = Is<Index>(cur)) obj = ix->obj;
            else return { UK_OPAQUE, nullptr };
            if ((cur != n || !slot) && ReadsStoredRef(cur)) return { UK_OPAQUE, nullptr };
            cur = obj;
        }
    }

    Target ExprTarget(Node *n, bool slot = false) {
        auto [k, u] = ChainUlt(n, slot);
        return UltTarget(k, u);
    }

    // The storage an argument hands a callee: the lvalue behind `&`, the
    // pointee of a reference or slice variable, the array a slice
    // expression views. A literal is a temporary; a stored reference read
    // out of a field, or a reference-returning call, is unknown.
    Target ArgTarget(Node *a) {
        if (auto u = Is<Unary>(a); u && u->op == T_BITAND) return ExprTarget(u->child);
        if (Is<Ident>(a)) return ExprTarget(a);
        if (auto se = Is<SliceExpr>(a)) return ExprTarget(se->obj);
        if (Is<ArrayLit>(a) || Is<StrLit>(a)) return { TG_NONE };
        return { TG_OPAQUE };
    }

    // A class root that is no parameter's (the checker's sentinel roots)
    // names storage this summary cannot describe.
    void NoteClass(set<int> &into, bool &opaque, VarDef *cls) {
        auto it = classparams.find(cls);
        if (it == classparams.end()) { opaque = true; return; }
        into.insert(it->second.begin(), it->second.end());
    }

    void NoteStorage(const Target &t, bool grow = false) {
        if (!effsum) return;
        switch (t.kind) {
            case TG_VAR:    (grow ? effsum->grownvars : effsum->vars).insert(t.v); break;
            case TG_CLASS:
                NoteClass(grow ? effsum->grown : effsum->params, effsum->opaque, t.v);
                break;
            case TG_OPAQUE: effsum->opaque = true; break;
            default:        break;
        }
    }

    void NoteInt(const Target &t) {
        if (!effsum) return;
        switch (t.kind) {
            case TG_VAR:    effsum->intvars.insert(t.v); break;
            case TG_CLASS:  NoteClass(effsum->intparams, effsum->intopaque, t.v); break;
            case TG_OPAQUE: effsum->intopaque = true; break;
            default:        break;
        }
    }

    // ------------------------------------------------------------------
    // Applying a callee's effects at a call.

    // A write into the storage place recvpid names, by the aliasing rules of
    // a direct write to it.
    void KillPlaceWrite(int recvpid, TypeExpr *only = nullptr, bool grow = false) {
        for (size_t i = 0; i < places.size(); i++)
            if (!OtherArray((int)i, only) &&
                AffectedByWrite((int)i, recvpid, UK_OPAQUE, nullptr, nullptr))
                WriteBump((int)i, grow);
    }

    // A write into storage a parameter root class names. None of this
    // body's own classes names one of its own variables (the arguments were
    // formed before it ran), so storage an own local owns survives, and
    // anything reached through a reference or owned by a global or an outer
    // local may be hit. Any other class -- the one an inlined body's
    // parameter kept, which stands for this body's arguments to it -- may
    // name whatever is reachable.
    void KillClassWrite(VarDef *cls, TypeExpr *only = nullptr, bool grow = false) {
        auto own = ownclasses.count(cls) != 0;
        for (size_t i = 0; i < places.size(); i++) {
            if (OtherArray((int)i, only)) continue;
            auto &P = places[i];
            auto hit = own ? P.ultkind == UK_OPAQUE ||
                                 (P.ultkind == UK_OWNED && OwnerTarget(P.ultv).kind == TG_VAR)
                           : AffectedByWrite((int)i, -1, UK_OPAQUE, nullptr, nullptr);
            if (hit) WriteBump((int)i, grow);
        }
    }

    void KillReachableInts() {
        for (auto v : intvars) if (Reach(v)) BumpVar(v);
    }

    // An integer written in storage unknown here: any reachable one.
    void OpaqueIntWriteKill() {
        NoteInt({ TG_OPAQUE });
        KillReachableInts();
    }

    // A write into the elements of storage tu owns (tk == UK_OWNED), or of
    // storage unknown here. No place lies in an element, but a reference to
    // one, or into one, measures the slice or array it holds -- which is
    // never a resizable array (§3.4).
    void ElementWriteKill(int tk, VarDef *tu) {
        if (tk == UK_STATIC) return;   // Static data is never writable.
        NoteStorage(UltTarget(tk, tu));
        for (size_t i = 0; i < places.size(); i++) {
            auto &P = places[i];
            if (P.refcrossed && P.inelem && AffectedByWrite((int)i, -1, tk, tu, nullptr))
                BumpPlace((int)i, 0);
        }
    }

    // A store or a resize at an lvalue inside an element: of the array the
    // chain indexes, or wherever a stored reference read after the element
    // leads, which may be any reachable storage.
    void ElementLvalKill(Node *lval) {
        auto [k, u] = ChainUlt(lval, true);
        if (k == UK_OPAQUE && !u) StorageWriteKill(UK_OPAQUE, nullptr, nullptr);
        else ElementWriteKill(k, u);
    }

    // Whether a value of type t holds a length by value: a slice, an array
    // other than a fixed one, or a fixed array, struct or enum holding one.
    // A nominal type whose instance is not at hand counts as one. With
    // `refs`, a reference anywhere in it counts too: storing one redirects
    // whatever place is reached through it. Without `lens`, only a
    // reference does.
    static bool HoldsLen(TypeExpr *t, bool refs = false, bool lens = true, int depth = 0) {
        if (!t || depth > 32) return true;
        auto any = [&](const vector<TypeExpr *> &fts) {
            for (auto ft : fts) if (ft && HoldsLen(ft, refs, lens, depth + 1)) return true;
            return false;
        };
        switch (t->kind) {
            case TY_SLICE:
                return lens;
            case TY_REF:
                return refs;
            case TY_ARRAY:
                return (lens && t->arr->akind != A_FIXED) ||
                       HoldsLen(t->arr->sub, refs, lens, depth + 1);
            case TY_STRUCT:
                return !t->struc->inst || any(t->struc->inst->ftypes);
            case TY_ENUM: case TY_VARIANT: {
                auto inst = t->kind == TY_ENUM ? t->enu->inst : t->var->adt->enu->inst;
                if (!inst) return true;
                for (auto &fts : inst->vftypes) if (any(fts)) return true;
                return false;
            }
            case TY_GENERIC:
                return true;
            default:
                return false;   // Scalars, references, functions.
        }
    }

    static bool HoldsRef(TypeExpr *t) { return HoldsLen(t, true, false); }

    // The slot a reference to a slice passed as `a` names: the slice lvalue
    // behind `&`, or where a reference variable points. One read out of a
    // field or an element, or returned by a call, points somewhere unknown.
    pair<int, VarDef *> ArgSlot(Node *a, Node *lv) {
        if (auto id = Is<Ident>(lv)) {
            if (id->vdef) return UltOf(id->vdef, true);
        } else if (lv != a && lv->exprtype && lv->exprtype->kind == TY_SLICE) {
            return ChainUlt(lv, true);
        }
        return { UK_OPAQUE, nullptr };
    }

    // A slice argument, or a reference to one, other than a slice
    // expression. The callee resizes neither: it may store another slice
    // into the slot a reference names, and write the elements the slice
    // views, where only references to elements measure a length or read the
    // references the elements hold.
    bool KillSliceArg(Node *a, Node *lv) {
        auto t = a->exprtype;
        auto st = IsSliceRef(t) ? t->ref->sub : t;
        if (!st || st->kind != TY_SLICE) return false;
        if (Is<ArrayLit>(lv) || Is<StrLit>(lv)) return true;   // A temporary.
        if (st != t) {
            auto [k, u] = ArgSlot(a, lv);
            SlotWriteKill(k, u);
        }
        auto lens = HoldsLen(st->sub), refs = HoldsRef(st->sub);
        if (lens || refs) {
            auto [k, u] = ChainUlt(lv);
            if (lens) ElementWriteKill(k, u);
            if (refs) RefSlotWriteKill(k, u, nullptr);
        }
        return true;
    }

    // A callee's resize or overwrite of the storage behind one of its
    // reference parameters, at the argument bound to it; with `grow`, which
    // only lengthens arrays there.
    void KillArgStorage(Node *a, bool grow = false) {
        auto lv = a;
        if (auto u = Is<Unary>(a); u && u->op == T_BITAND) lv = u->child;
        if (!Is<SliceExpr>(lv) && KillSliceArg(a, lv)) return;
        auto t = ArgTarget(a);
        NoteStorage(t, grow);
        // An array whose elements hold no length and no reference (scalars,
        // a struct of scalars) holds no other array and leads to none, so a
        // write through it changes the length of an array of its own type only.
        auto at = lv->exprtype;
        if (at && at->kind == TY_REF) at = at->ref->sub;
        auto sub = at && at->kind == TY_ARRAY ? at->arr->sub : nullptr;
        auto only = sub && !HoldsLen(sub, true) ? at : nullptr;
        switch (t.kind) {
            case TG_NONE:
                return;
            case TG_OWN: case TG_VAR: {
                // The argument's own place is the precise target; a struct
                // or a slice expression has none, so all of the variable goes.
                auto pid = Is<SliceExpr>(lv) ? -1 : PlaceOf(lv);
                if (pid >= 0) KillPlaceWrite(pid, only, grow);
                else StorageWriteKill(UK_OWNED, t.v, t.v, only, grow);
                return;
            }
            case TG_CLASS:
                KillClassWrite(t.v, only, grow);
                return;
            default:
                StorageWriteKill(UK_OPAQUE, nullptr, nullptr, only, grow);
                return;
        }
    }

    // A callee's write of the integer behind one of its reference
    // parameters. Only a variable is a tracked base: the argument names one
    // directly or through a reference variable, or a stored reference read
    // on the way could lead to any reachable one.
    void KillArgInt(Node *a) {
        auto lv = a;
        if (auto u = Is<Unary>(a); u && u->op == T_BITAND) lv = u->child;
        if (auto id = Is<Ident>(lv); id && id->vdef) {
            auto v = id->vdef;
            if (IntBaseVar(v)) {
                NoteInt(OwnerTarget(v));
                if (mode == M_RECORD) RecordSet(v, Term {}, false);   // As in PointeeWriteKill.
                BumpVar(v);
                return;
            }
            if (!v->type || v->type->kind != TY_REF) return;
            auto [k, u] = UltOf(v);
            if (k == UK_STATIC) return;
            if (k == UK_OWNED) {
                if (IntBaseVar(u)) {
                    NoteInt(OwnerTarget(u));
                    if (mode == M_RECORD) RecordSet(u, Term {}, false);
                    BumpVar(u);
                }
                return;
            }
            NoteInt(UltTarget(k, u));
            KillReachableInts();
            return;
        }
        auto t = ExprTarget(lv);
        if (t.kind == TG_OPAQUE || t.kind == TG_CLASS) {
            NoteInt(t);
            KillReachableInts();
        }
    }

    // Kills for a call with known effects, each translated to what it names
    // here: a parameter's to the argument bound to it, a global's or outer
    // local's to that variable. The translated effects are recorded on the
    // same paths, so a summary includes what the body's callees do.
    void ApplyEffects(const Effects &e, const vector<Node *> &an) {
        if (e.opaque) { KillByCall(); return; }
        for (auto j : e.params) {
            if (j >= (int)an.size()) { KillByCall(); return; }
            KillArgStorage(an[j]);
        }
        for (auto j : e.grown) {
            if (e.params.count(j)) continue;
            if (j >= (int)an.size()) { KillByCall(); return; }
            KillArgStorage(an[j], true);
        }
        for (auto v : e.vars) StorageWriteKill(UK_OWNED, v, v);
        for (auto v : e.grownvars)
            if (!e.vars.count(v)) StorageWriteKill(UK_OWNED, v, v, nullptr, true);
        if (e.intopaque) {
            OpaqueIntWriteKill();
            return;
        }
        for (auto j : e.intparams) {
            if (j >= (int)an.size()) {
                OpaqueIntWriteKill();
                return;
            }
            KillArgInt(an[j]);
        }
        for (auto v : e.intvars) {
            NoteInt(OwnerTarget(v));
            BumpVar(v);
        }
    }

    // Kills for a call into user code: the summarized effects of its target
    // (of every target, for a tag dispatch), or the blanket kill where there
    // is no summary to consult.
    void CallKills(Call *c) {
        Effects e;
        auto known = c->spec || !c->dispatch.empty();
        auto merge = [&](FnSpec *sp) {
            auto it = effects.find(sp);
            if (it == effects.end()) known = false;
            else e.Merge(it->second);
        };
        if (c->spec) merge(c->spec);
        for (auto d : c->dispatch) merge(d);
        if (!known) { KillByCall(); return; }
        // The callee writes the variables this call passes for its free
        // variables, where the optimizer copied them.
        if (!c->fvremap.empty()) {
            auto remap = [&](set<VarDef *> &vs) {
                set<VarDef *> out;
                for (auto v : vs) out.insert(c->FreeVarArg(v));
                vs = std::move(out);
            };
            remap(e.vars);
            remap(e.grownvars);
            remap(e.intvars);
        }
        ApplyEffects(e, c->ArgNodes());
    }

    // ------------------------------------------------------------------
    // Call sites: what a caller proves about the arguments it passes.

    static bool HasLen(TypeExpr *t) {
        return t && (t->kind == TY_REF || t->kind == TY_SLICE || t->kind == TY_ARRAY);
    }

    static bool LenTrackable(TypeExpr *t) {
        if (t && t->kind == TY_REF) t = t->ref->sub;
        return t && (t->kind == TY_SLICE || (t->kind == TY_ARRAY && t->arr->akind != A_FIXED));
    }

    const Iface &InterfaceOf(FnSpec *sp) {
        auto it = ifaces.find(sp);
        if (it != ifaces.end()) return it->second;
        auto &f = ifaces[sp];
        f.bases.push_back({ false, -1 });
        for (size_t j = 0; j < sp->params.size(); j++) {
            auto p = sp->params[j];
            if (IntBaseVar(p)) f.bases.push_back({ false, (int)j });
            else if (LenTrackable(p->type)) f.bases.push_back({ true, (int)j });
        }
        return f;
    }

    // The length a slice or reference variable takes from the place it is
    // bound to: `let w = &a` and `let v = s` name arrays whose length the
    // facts may already know. This is what carries a length through the
    // parameter bindings of an inlined call.
    Term BoundLenOf(Node *init) {
        if (auto u = Is<Unary>(init); u && u->op == T_BITAND) init = u->child;
        // A bytes_of view of a fixed array of scalars is its element region:
        // the count times the scalar's width, a constant.
        if (auto c = Is<Call>(init); c && c->builtin == B_BYTES_OF && c->args.size() == 1) {
            auto t = c->args[0]->exprtype;
            if (t && t->kind == TY_REF) t = t->ref->sub;
            if (!t || t->kind != TY_ARRAY || t->arr->akind != A_FIXED || t->arr->size < 0)
                return {};
            auto e = t->arr->sub;
            auto w = !e ? 0 : e->kind == TY_INT ? IntBits(e->intstorage) / 8
                    : e->kind == TY_FLT ? (e->fltstorage == FS_F32 ? 4 : 8) : 0;
            if (!w || t->arr->size >= CCAP / w) return {};
            return Term { true, Zero(), t->arr->size * w };
        }
        if (!Is<Ident>(init) && !Is<Dot>(init)) return {};
        // A field converted to the slice it binds views the field's array
        // whole: its length is that array's, at the place `.len` of the
        // field names.
        if (auto d = Is<Dot>(init); d && init->exprtype && init->exprtype->kind == TY_SLICE) {
            auto ft = FieldTypeOf(d);
            if (ft && ft->kind == TY_ARRAY && ft->arr->akind != A_FIXED) {
                auto pid = PlaceOf(init, nullptr, nullptr, ft);
                return pid >= 0 ? Term { true, LenBase(pid), 0 } : Term {};
            }
        }
        return LenTermOf(init);
    }

    // The length of the array an argument passes, in the caller's current
    // state -- the callee reads it at entry, after every argument has been
    // evaluated. Behind `&` or a reference variable it is the place's
    // length; a slice expression's is what its bounds just stated; a
    // literal's is its element count.
    Term ArgLenTerm(Node *a, const Term &slen) {
        if (auto u = Is<Unary>(a); u && u->op == T_BITAND) a = u->child;
        if (Is<SliceExpr>(a)) return slen;
        if (auto t = FreshLenOf(a); t.ok) return t;
        return LenTermOf(a);
    }

    // ------------------------------------------------------------------
    // `requires` clauses (§7.17). The asserts at the head of a body check its
    // function's clause (Requirement). Each call is judged against them in
    // the caller's state, with the arguments in the place of the parameters
    // the clause names, and a check that every call makes unnecessary goes
    // (SettleClauses). A call that returns has shown the clause to its
    // caller. That a clause holds in the body it guards may be used at the
    // calls that body makes of the same function: whichever call ran first
    // was shown to meet it by a body no such call had entered.

    struct Clause {
        vector<Call *> checks;   // At the head of the body, one per conjunct.
        vector<char> atentry;    // Which of them what is known at entry proves,
        vector<char> open;       // and which some call does not establish.
        set<Call *> sites;       // The calls judged.
    };
    map<FnSpec *, Clause> clauses;

    // The outcome at one call, for one conjunct: for the report on each
    // function (Claims) and --bce-lines.
    struct SiteVerdict { Line call; SFunction *caller; const Requirement *req; string here; bool ok; };
    vector<SiteVerdict> siteverdicts;
    map<pair<int, int>, pair<int, int>> siteout;   // (file, line) -> (established, not).

    // What a parameter stands for while a clause is read at a call: the
    // argument's value or its array's length, where the state names one,
    // and a struct argument itself for the fields the clause reads behind it.
    // And a captured variable, where the call was copied along with it
    // (Call::fvremap): the copy.
    struct Passed {
        Term val, len;
        Node *arg = nullptr;
        VarDef *copy = nullptr;
        bool nonzero = false;   // NonZeroU64.
    };
    using PassedArgs = unordered_map<VarDef *, Passed>;
    const PassedArgs *passed = nullptr;
    const Passed *PassedFor(VarDef *v) const {
        if (!passed) return nullptr;
        auto it = passed->find(v);
        return it == passed->end() ? nullptr : &it->second;
    }

    // The length of the array or slice a passes on, where slen is that of a
    // slice expression.
    Term PassedLen(Node *a, const Term &slen) {
        if (Is<SliceExpr>(a)) return slen;
        auto t = FreshLenOf(a);
        return t.ok ? t : BoundLenOf(a);
    }

    PassedArgs ArgsOf(Call *c, FnSpec *sp, const vector<Node *> &an, const vector<Term> &vals,
                      const vector<Term> &slens, bool moved) {
        PassedArgs args;
        PassFreeVars(c, args);
        auto structof = [](TypeExpr *t) {
            if (t && t->kind == TY_REF) t = t->ref->sub;
            return t && t->kind == TY_STRUCT ? t : nullptr;
        };
        for (size_t j = 0; j < sp->params.size(); j++) {
            auto &p = args[sp->params[j]];
            if (moved || j >= an.size()) continue;
            // Not a case function's variant: its fields are not told
            // apart from those another variant has at the same index.
            auto st = structof(sp->params[j]->type);
            if (st && st == structof(an[j]->exprtype)) p.arg = an[j];
            p.val = vals[j];
            p.nonzero = NonZeroU64(an[j]);
            if (!LenTrackable(sp->params[j]->type)) continue;
            p.len = PassedLen(an[j], slens[j]);
        }
        return args;
    }

    void PassFreeVars(Call *c, PassedArgs &args) {
        for (auto [v, copy] : c->fvremap) {
            auto &p = args[v];
            p = Passed {};
            p.copy = copy;
            if (IntBaseVar(copy)) p.val = Term { true, VarBase(copy), 0 };
            auto pid = LenTrackable(copy->type) ? PlaceOfVar(copy) : -1;
            if (pid >= 0) p.len = Term { true, LenBase(pid), 0 };
        }
    }

    // Reads clauses at a call while it lives. A derived term is remembered
    // by its node, and the clause's are read again at every call.
    struct AtCall {
        BCE &b;
        PassedArgs args;
        decltype(BCE::derived) derived;
        vector<Node *> *log;
        AtCall(BCE &b, PassedArgs a) : b(b), args(std::move(a)), log(b.derivedlog) {
            derived.swap(b.derived);
            b.derivedlog = nullptr;
            b.passed = &args;
        }
        ~AtCall() {
            b.passed = nullptr;
            b.derivedlog = log;
            b.derived.swap(derived);
        }
    };

    static string Conjunct(const Requirement *req, const string &here) {
        return cat("`", RequirementText(*req), "`", here.empty() ? "" : cat(" (here `", here, "`)"));
    }

    // One conjunct at one call, written in `caller`, whose text stands
    // `within` bodies deep in the inlined ones the walk is in.
    void JudgeAtCall(Line call, const Requirement *req, const string &here, bool ok,
                     size_t within) {
        siteverdicts.push_back({ call, within ? inlined[within - 1]->sf : judging ? judging->sf : nullptr,
                                 req, here, ok });
        auto &e = siteout[{ call.fileidx, call.line }];
        if (ok) e.first++;
        else e.second++;
        if (!ok) RefuseOpen(call, req, here, within);
    }

    // The error for a call in checkfree code which leaves a conjunct to be
    // checked.
    void RefuseOpen(Line call, const Requirement *req, const string &here, size_t within) {
        if (checkfree.spans.empty()) return;
        auto own = InnermostSpan(checkfree.spans, call);
        string who;
        if (own) {
            who = Claiming(own);
        } else {
            vector<FnSpec *> in { judging };
            for (size_t i = 0; i < within; i++) in.push_back(inlined[i]->spec);
            vector<SFunction *> path;
            for (auto sp : ChainOf(checkfree, in)) path.push_back(sp->sf);
            if (path.empty()) return;
            // The optimizer leaves no InlineBlock of a body that became an
            // expression, or of statements it moved out.
            auto writer = WriterOf(call);
            if (writer && writer != path.back()) path.push_back(writer);
            who = Claiming(path[0]);
            for (size_t i = 1; i < path.size(); i++)
                who += cat(i == 1 ? " calls " : ", which calls ", path[i]->qname);
            if (path.size() > 1) who += ", which";
        }
        Refuse(call, cat(who, " calls ", req->sf->qname, " without establishing what it requires: ",
                         Conjunct(req, here)));
    }

    // An error at l, reported once however many copies of the code reach it.
    void Refuse(Line l, string msg) {
        for (auto &f : claimfails)
            if (f.line.fileidx == l.fileidx && f.line.line == l.line && f.msg == msg) return;
        claimfails.push_back({ l, {}, std::move(msg) });
    }

    // Call c against the clause of sp, one of the functions it may run, as
    // the arguments have been evaluated and before the call's effects. Each
    // conjunct is judged where the ones before it hold, as their checks run.
    // In M_REFUTE, the conjunct that is false, if one is.
    const Requirement *CallMeets(Call *c, FnSpec *sp, const vector<Node *> &an,
                                 const vector<Term> &vals, const vector<Term> &slens, bool moved) {
        auto it = clauses.find(sp);
        if (it == clauses.end()) return nullptr;
        auto &cl = it->second;
        AtCall at(*this, ArgsOf(c, sp, an, vals, slens, moved));
        // Which of several functions ran is not known, so neither is whose
        // clause held.
        optional<TemporaryFacts> alternative;
        if (c->spec != sp) alternative.emplace(*this);
        for (size_t k = 0; k < cl.checks.size(); k++) {
            auto check = cl.checks[k];
            auto cond = check->FirstArg();
            if (mode == M_JUDGE) {
                auto ok = c->MetRequirement(k) || ProbeCondition(cond, true);
                if (!ok) cl.open[k] = true;
                JudgeAtCall(c->line, check->req,
                            ok && !explain ? string() : RequirementText(*check->req, &an), ok,
                            inlined.size());
            } else if (mode == M_REFUTE) {
                auto ok = ProbeCondition(cond, true);
                if (!ok && ProbeCondition(cond, false)) return check->req;
                if (ok && c->spec == sp && k < 32) c->reqsmet |= 1u << k;
            }
            CondFacts(cond, true);
        }
        if (mode == M_JUDGE) cl.sites.insert(c);
        return nullptr;
    }

    // Names what a call's arguments and the clauses it is judged against
    // read, ahead of any walk: a kill reaches only the variables and places
    // that have been named, and a clause's need not be in this body's text.
    void MarkCall(Call *c) {
        auto an = c->ArgNodes();
        for (auto a : an) if (LenTrackable(a->exprtype)) BoundLenOf(a);
        auto mark = [&](FnSpec *sp) {
            auto it = clauses.find(sp);
            if (it == clauses.end() && sp->promises.empty()) return;
            AtCall at(*this, ArgsOf(c, sp, an, vector<Term>(an.size()), vector<Term>(an.size()), false));
            for (auto r : sp->results) if (r) at.args[r];
            function<void(Node *)> reads = [&](Node *n) {
                if (auto id = Is<Ident>(n)) {
                    auto p = PassedFor(id->vdef);
                    NoteVar(p ? p->copy : id->vdef);
                } else if (auto d = Is<Dot>(n); d && d->member == B_LEN) {
                    LenTermOf(d->obj);
                } else {
                    n->Children(reads);
                }
            };
            if (it != clauses.end())
                for (auto check : it->second.checks) reads(check->FirstArg());
            for (auto &p : sp->promises) reads(p.cond);
        };
        if (c->spec) mark(c->spec);
        for (auto d : c->dispatch) mark(d);
    }

    // Call c against the clauses of all it may run: false if it can only fail.
    bool CallMeets(Call *c, const vector<Node *> &an, const vector<Term> &vals,
                   const vector<Term> &slens, bool moved) {
        if (mode == M_REFUTE && Infeasible()) return true;
        const Requirement *never = nullptr;
        auto all = true;
        auto meets = [&](FnSpec *sp) {
            auto r = CallMeets(c, sp, an, vals, slens, moved);
            if (!r) all = false;
            else if (!never) never = r;
        };
        if (c->spec) meets(c->spec);
        for (auto d : c->dispatch) meets(d);
        if (mode == M_REFUTE && never && all)
            refuted.push_back({ c, judging,
                cat("this call can only fail: ", never->sf->qname, " requires ",
                    Conjunct(never, RequirementText(*never, &an)),
                    ", which is never so at this point") });
        return !never || !all;
    }

    // `ensures` clauses (§7.18). In the walk of the code as written
    // (RefuteAll), each return of a function that has one is judged against
    // it, from the function's own text, its `requires` clause and what the
    // functions it calls promise: nothing its callers prove. A call in either
    // walk then states the clause for its caller, about the lengths its
    // arguments have once it returned, and about its results. What that proves
    // is marked in the code as written, where the calls are still
    // calls: a body inlined in the place of one may not say as much.

    bool Judges() const { return mode == M_JUDGE || mode == M_REFUTE; }

    // What each result of the last run of a call is, a value or a length,
    // while the generation stands (as for `derived`).
    unordered_map<const Call *, pair<vector<Term>, int>> callresults;
    Term CallResult(const Call *c, size_t i) {
        auto it = mode == M_KILLS ? callresults.end() : callresults.find(c);
        return it != callresults.end() && it->second.second == nextgen && i < it->second.first.size()
                   ? it->second.first[i] : Term {};
    }

    // Whether the argument a, passed by reference, still names the array or
    // struct it did before the call: a path the callee cannot point elsewhere.
    bool NamesSame(Node *a) {
        if (auto u = Is<Unary>(a); u && u->op == T_BITAND) a = u->child;
        for (;; a = Is<Dot>(a)->obj) {
            if (auto id = Is<Ident>(a))
                return id->vdef && (id->vdef->type->kind != TY_REF || !id->vdef->isvar);
            auto d = Is<Dot>(a);
            if (!d || !d->IsField()) return false;
            auto t = FieldTypeOf(d);
            if (!t || t->kind == TY_REF || t->kind == TY_GENERIC) return false;
        }
    }

    // Joins what is known after the branches of an if, `thenf` and the current
    // flow. A value of type t both give a term to, each in its own flow, gets
    // one base, which the join relates to what each branch knew of its own.
    template<typename F, typename G> Term MeetValues(TypeExpr *t, Flow thenf, F thenval, G elseval) {
        small_vector<Phi, 1> val;
        auto u64val = t && t->kind == TY_INT && t->intstorage == IS_U64;
        if (MachineInt(t) || u64val) {
            auto usable = [&](const Term &v) {
                return CmpAdmissible(v) &&
                       (!u64val || (NoWrap(v, IS_U64) && Query(Zero(), v.b, v.off)));
            };
            auto et = elseval();
            auto eok = usable(et);
            std::swap(thenf, flow);
            auto tt = thenval();
            auto tok = usable(tt);
            std::swap(thenf, flow);
            if (tok && eok) {
                auto p = IndexTypeTerm(t);
                val.push_back({ p.ok ? p.b : TmpBase(), tt, et });
            }
        }
        flow = Meet(thenf, flow, val);
        return val.empty() ? Term {} : Term { true, val[0].p, 0 };
    }

    // A simple integer result computed from constants and arguments, as in
    // std's min, max, clamp and abs. The caller's walk can read the body at
    // the call, but cannot track writes to storage only the body names.
    map<const FnSpec *, bool> choosers;
    bool Chooses(const FnSpec *sp) {
        if (!sp || !sp->body || sp->rets.size() != 1 || sp->rets[0]->kind != TY_INT) return false;
        auto [it, isnew] = choosers.insert({ sp, false });
        if (!isnew) return it->second;
        function<bool(Node *)> plain = [&](Node *n) {
            if (auto id = Is<Ident>(n)) {
                if (id->genericint) return true;
                auto v = id->vdef;
                if (!v || !v->type || v->type->kind != TY_INT) return false;
                return (v->isparam && v->ownerspec == sp) || (!v->isvar && KnownGlobalInt(v));
            }
            if (!Is<IntLit>(n) && !Is<Unary>(n) && !Is<Binary>(n) && !Is<AsCast>(n))
                return false;
            auto ok = true;
            RunChildren(n, [&](Node *ch) { ok = ok && plain(ch); });
            return ok;
        };
        // `returns`: by a return, where a value alone goes nowhere.
        function<bool(Node *, bool)> value = [&](Node *n, bool returns) {
            if (auto r = Is<Return>(n))
                return r->target == sp->sf && r->vals.size() == 1 && value(r->vals[0], false);
            if (auto fi = Is<IfExpr>(n))
                return fi->elseb && plain(fi->cond) && value(fi->thenb, returns) &&
                       value(fi->elseb, returns);
            auto b = Is<Block>(n);
            if (!b) return n && !returns && plain(n);
            for (auto st : b->stmts) {
                auto last = !b->tail && st == b->stmts.back();
                auto fi = Is<IfExpr>(st);
                if (last ? !value(st, true)
                         : !fi || fi->elseb || !plain(fi->cond) || !value(fi->thenb, true))
                    return false;
            }
            return b->tail ? value(b->tail, returns) : !b->stmts.empty();
        };
        return choosers[sp] = value(sp->body, false);
    }

    // What the body of such a function returns: n, or the statements of a
    // block from the i'th on.
    Term Chosen(TypeExpr *t, Node *n, size_t i = 0) {
        if (auto r = Is<Return>(n)) return Chosen(t, r->vals[0]);
        auto b = Is<Block>(n);
        auto fi = Is<IfExpr>(!b ? n : i < b->stmts.size() ? b->stmts[i] : nullptr);
        if (b && !fi) return Chosen(t, i < b->stmts.size() ? b->stmts[i] : b->tail);
        if (!fi) return TermOf(n);
        auto elsef = flow;
        CondFacts(fi->cond, true);
        auto tt = Chosen(t, fi->thenb);
        std::swap(flow, elsef);
        CondFacts(fi->cond, false);
        auto et = fi->elseb ? Chosen(t, fi->elseb) : Chosen(t, b, i + 1);
        return MeetValues(t, std::move(elsef), [&] { return tt; }, [&] { return et; });
    }

    // States what the callee of c promises, after the call's kills. `given`
    // has the arguments as they were passed (ArgsOf), which those passed by
    // value still are.
    void Grant(Call *c, const vector<Node *> &an, PassedArgs given, bool moved) {
        auto sp = c->spec;
        for (size_t j = 0; j < sp->params.size(); j++) {
            auto t = sp->params[j]->type;
            auto &p = given[sp->params[j]];
            if (t->kind != TY_REF) continue;
            if (moved || j >= an.size() || !NamesSame(an[j])) p = Passed {};
            else if (LenTrackable(t)) p.len = PassedLen(an[j], {});
        }
        PassFreeVars(c, given);
        vector<Term> results;
        if (Chooses(sp)) {
            AtCall at(*this, given);
            results.push_back(Chosen(sp->rets[0], sp->body));
        }
        for (size_t i = 0; i < sp->results.size(); i++) {
            auto v = sp->results[i];
            if (i < results.size() && results[i].ok) {
                if (v) given[v].val = results[i];
                continue;
            }
            Term r;
            if (v && v->type->kind == TY_INT) {
                auto s = v->type->intstorage;
                r = IsIndexT(v->type) ? IndexTypeTerm(v->type) : TypeRangeTerm(v->type);
                if (!r.ok && (s == IS_I64 || (s == IS_U64 && PromisesValue(sp, v))))
                    r = Term { true, TmpBase(), 0 };
                if (s == IS_U64 && r.ok) AddFactB(Zero(), r.b, 0);
                given[v].val = r;
            } else if (v && LenTrackable(v->type)) {
                r = Term { true, TmpBase(), 0 };
                AddFactB(Zero(), r.b, 0);
                AddFactB(r.b, Zero(), LENMAX);
                given[v].len = r;
            }
            results.resize(max(results.size(), i + 1));
            results[i] = r;
        }
        {
            AtCall at(*this, std::move(given));
            for (auto &p : sp->promises) CondFacts(p.cond, true);
        }
        callresults[c] = { std::move(results), nextgen };
    }

    // v has just been set to a result of a call, which t is, or the length of.
    void TakesResult(VarDef *v, const Term &t) {
        if (IntBaseVar(v)) {
            AddFactB(VarBase(v), t.b, t.off);
            AddFactB(t.b, VarBase(v), SatSub(0, t.off));
        } else if (LenTrackable(v->type)) {
            if (auto pid = PlaceOfVar(v); pid >= 0) ExactLenIs(pid, t);
        }
    }

    // Whether a clause of sp compares its u64 result v itself, give or take
    // another value, which shows v to be within i64 (CmpTerms).
    static bool PromisesValue(const FnSpec *sp, const VarDef *v) {
        function<bool(Node *)> reads = [&](Node *n) {
            if (auto id = Is<Ident>(n)) return id->vdef == v;
            auto b = Is<Binary>(n);
            return b && (b->op == T_PLUS || b->op == T_MINUS) && (reads(b->left) || reads(b->right));
        };
        return any_of(sp->promises.begin(), sp->promises.end(), [&](const FnSpec::Promise &p) {
            auto b = Is<Binary>(p.cond);
            return b && (reads(b->left) || reads(b->right));
        });
    }

    // The expressions a function's body or a return yields its one result
    // by, each judged in the state it ends in, and the bodies deferred there,
    // which run before the caller goes on.
    unordered_set<const Node *> yields;
    vector<Defer *> deferred;

    void NoteYields(Node *n) {
        if (!n) return;
        if (auto b = Is<Block>(n)) {
            NoteYields(b->tail);
        } else if (auto fi = Is<IfExpr>(n); fi && fi->elseb) {
            NoteYields(fi->thenb);
            NoteYields(fi->elseb);
        } else if (auto m = Is<MatchExpr>(n)) {
            for (auto &arm : m->arms) NoteYields(arm.body);
        } else if (n->exprtype && n->exprtype->kind != TY_VOID) {
            yields.insert(n);
        }
    }

    // What a return knows of one result, as of generation gen.
    struct Yielded { Term t; int gen = 0; };

    // Result i as the value n gives it, which has just been evaluated: a base
    // of its own, which nothing that runs before the return changes. Only the
    // length of what a reference names still can: it stays the array's own
    // (Lasts).
    Yielded YieldedTerm(size_t i, Node *n) {
        auto v = i < judging->results.size() ? judging->results[i] : nullptr;
        if (!v) return {};
        Term t;
        if (auto c = Is<Call>(n); c && c->rettypes.size() > 1) t = CallResult(c, i);
        else if (v->type->kind != TY_INT) t = PassedLen(n, slicelen);
        else t = TermOf(n);
        if (v->type->kind == TY_INT && v->type->intstorage == IS_U64 && !NonNegTerm(t)) return {};
        if (!CmpAdmissible(t)) return { TypeRangeTerm(v->type), nextgen };
        if (v->type->kind == TY_REF) return { t, nextgen };
        Term r { true, TmpBase(), 0 };
        AddFactB(r.b, t.b, t.off);
        AddFactB(t.b, r.b, SatSub(0, t.off));
        return { r, nextgen };
    }

    // Whether y, a length behind a reference, is still what it was when the
    // reference was evaluated.
    bool Lasts(const Yielded &y) {
        return y.gen == nextgen || (y.t.b.kind == BK_LEN && LenBase(y.t.b.id) == y.t.b);
    }

    // An ensures clause is never evaluated. Even an operand that contributes
    // nothing to a bound (as in (x / n) & 1) must be defined at the return.
    bool DefinedPromise(Node *n) {
        auto ok = true;
        n->Children([&](Node *ch) { ok = ok && DefinedPromise(ch); });
        if (!ok) return false;
        if (auto b = Is<Binary>(n); b && (b->op == T_DIV || b->op == T_MOD))
            return SafeDivision(b, b->op, OpType(b), b->left, b->right);
        if (auto ac = Is<AsCast>(n); ac && IsIndexT(ac->totype))
            return InIndexRange(ac->totype, TermOf(ac->child), IndexLength(ac->totype));
        return true;
    }

    // The function being judged returns `results` at `at`, which is null
    // where its body ends.
    void JudgeReturn(Node *at, const vector<Yielded> &results) {
        if (Infeasible()) return;
        TemporaryFacts now(*this);
        for (auto it = deferred.rbegin(); it != deferred.rend(); ++it) StripKills((*it)->body);
        PassedArgs given;
        for (size_t i = 0; i < judging->results.size(); i++)
            if (auto v = judging->results[i]) {
                auto &p = given[v];
                if (i >= results.size()) continue;
                if (v->type->kind == TY_INT) p.val = results[i].t;
                else if (v->type->kind != TY_REF || Lasts(results[i])) p.len = results[i].t;
            }
        AtCall reading(*this, std::move(given));
        for (auto &p : judging->promises) {
            auto defined = DefinedPromise(p.cond);
            if (!defined || !ProbeCondition(p.cond, true)) {
                auto never = defined && ProbeCondition(p.cond, false);
                refuted.push_back({ at, judging,
                    cat("fn ", judging->sf->qname, " ensures ", Conjunct(p.req, ""), ", which ",
                        never ? "never holds" : "is not proven",
                        at ? " at this return" : " where its body ends",
                        never ? "" : at ? ": assert it before returning" : ": assert it there"),
                    true });
            }
            CondFacts(p.cond, true);
        }
    }

    // Different specializations of one body can make different calls at
    // the same source position. Only the targets of one dispatch share a
    // verdict.
    struct Refutation {
        Node *node;              // Null where the body of `in` ends.
        FnSpec *in;
        string msg;
        bool unproven = false;   // Of an `ensures` clause: an error wherever it is.
    };
    vector<Refutation> refuted;

    // Operation n fails wherever a run gets to it (M_REFUTE). Nothing after
    // it runs, so what fails for the same reason is not reported as well.
    // A call with a clause leaves the state alone: each is judged by itself.
    // `relation`: no constant has a part in it.
    template<typename Why>
    void CanOnlyFail(Node *n, string_view what, Why why, bool relation = false) {
        if (Infeasible() || (!relation && Excused(n))) return;
        refuted.push_back({ n, judging, cat("this ", what, " can only fail: ", why()) });
        Never();
    }

    // A generic's constants and array lengths make some of its code
    // unreachable in some of its instances, by conditions that can say
    // anything (`for i in min(N, 3)`, `if empty(xs)`). So where an instance's
    // own constants may be what makes n fail, n is only refused if the
    // instance is sure to get to it.
    bool Excused(Node *n) const {
        return (doubt || mayhaveleft) && (sized || !n->expansiontrace.empty());
    }

    bool sized = false;         // The body is an instance for a constant or a length.
    bool weighing = false;      // It is, or has expansions: the members below count.
    int doubt = 0;              // Conditions around the walk that the facts do not decide.
    bool mayhaveleft = false;   // The body may have been left before getting here.

    bool Weighing() const { return weighing && mode == M_REFUTE; }

    struct Doubt {
        BCE &b;
        bool on;
        Doubt(BCE &b, bool on) : b(b), on(on) { b.doubt += on; }
        ~Doubt() { b.doubt -= on; }
    };

    static bool HasSize(const TypeExpr *t) {
        if (!t) return false;
        auto any = [](const vector<TypeExpr *> &ts) { return any_of(ts.begin(), ts.end(), HasSize); };
        switch (t->kind) {
            case TY_CONSTARG: return true;
            case TY_ARRAY:    return t->arr->size >= 0 || HasSize(t->arr->sub);
            case TY_REF:      return HasSize(t->ref->sub);
            case TY_SLICE:    return HasSize(t->sub);
            case TY_STRUCT:   return any(t->struc->args);
            case TY_ENUM:     return any(t->enu->args);
            default:          return false;
        }
    }

    // Whether sp, a function it is written in, or one whose function value it
    // runs is generic over a constant or over a type with an array's size.
    static bool IsSized(const FnSpec *sp) {
        for (; sp; sp = sp->lexparent) {
            for (auto &b : sp->bindings) if (HasSize(b.second)) return true;
            for (auto &f : sp->fnvals) if (f.second.env != sp && IsSized(f.second.env)) return true;
        }
        return false;
    }

    static bool HasExpansions(Node *n) {
        auto any = !n->expansiontrace.empty();
        if (!any) RunChildren(n, [&](Node *ch) { any = any || HasExpansions(ch); });
        return any;
    }

    // n on one line, without the parentheses its tree puts around it.
    string SourceText(Node *n) {
        auto s = ExprText(n);
        if (auto nl = s.find('\n'); nl != string::npos) {
            string line;
            for (auto c : s) {
                if (c == '\n' || c == ' ') { if (!line.empty() && line.back() != ' ') line += ' '; }
                else line += c;
            }
            s = std::move(line);
        }
        if (s.size() < 2 || s[0] != '(') return s;
        auto depth = 0;
        for (size_t i = 0; i < s.size(); i++) {
            depth += s[i] == '(' ? 1 : s[i] == ')' ? -1 : 0;
            if (!depth) return i + 1 == s.size() ? s.substr(1, i - 1) : s;
        }
        return s;
    }

    // Whether x > y + d in every state the facts allow. The value a wrapped
    // i64 addition gave instead of x or y lies outside [0, 2^48], so a check
    // that both be in range of a length fails for that one too.
    bool Above(const Term &x, const Term &y, int64_t d = 0) {
        if (!x.ok || !y.ok) return false;
        auto c = SatSub(SatSub(SatSub(x.off, y.off), d), 1);
        // A bound clamped at -CCAP is weaker to state, but stronger to ask for.
        return c > -CCAP && Query(y.b, x.b, c);
    }

    // Whether a constant lies between the two that makes x > y + d, where
    // xs and ys are their texts: a value against itself needs none.
    bool ByConstants(const string &xs, const Term &x, const string &ys, const Term &y, int64_t d) {
        if (xs == ys) return false;
        auto xl = Dist(Zero(), x.b), yu = Dist(y.b, Zero());
        return xl != INF && yu != INF && SatSub(x.off, xl) > SatAdd(SatAdd(yu, y.off), d);
    }

    // The constants that make x > y + d, for an error to show: how high x is
    // at least and y at most. Empty where a relation between the two does.
    string AboveBy(const string &xs, const Term &x, const string &ys, const Term &y, int64_t d) {
        if (!ByConstants(xs, x, ys, y, d)) return {};
        auto xl = Dist(Zero(), x.b), xu = Dist(x.b, Zero());
        auto yl = Dist(Zero(), y.b), yu = Dist(y.b, Zero());
        auto lo = SatSub(x.off, xl), hi = SatAdd(yu, y.off);
        string s;
        auto say = [&](const string &text, int64_t v, bool exact, string_view side) {
            if (text == cat(v)) return;
            s += cat(s.empty() ? " (" : ", ", text, exact ? " is " : side, v);
        };
        say(xs, lo, xu != INF && xu == -xl, " is at least ");
        say(ys, hi, yl != INF && yl == -yu, " is at most ");
        return s.empty() ? s : s + ")";
    }

    // Refutes n where x <= y + d never holds, which `claim` says in the
    // words of the source.
    bool RefuteAbove(Node *n, string_view what, const string &claim, const string &xs, const Term &x,
                     const string &ys, const Term &y, int64_t d) {
        if (!Above(x, y, d)) return false;
        CanOnlyFail(n, what, [&] {
            return cat("`", claim, "` is never so at this point", AboveBy(xs, x, ys, y, d));
        }, !ByConstants(xs, x, ys, y, d));
        return true;
    }

    // Value x of xn, against the length len of the array `of` names:
    // 0 <= x and x <= len + d.
    template<typename Name> void RefuteRange(Node *n, string_view what, Node *xn, const Term &x,
                                             Name of, const Term &len, int64_t d) {
        auto neg = Above(Zeroes(), x);
        if (!neg && !Above(x, len, d)) return;
        auto xs = SourceText(xn), ls = cat(of(), ".len");
        if (neg) RefuteAbove(n, what, cat(xs, " >= 0"), "0", Zeroes(), xs, x, 0);
        else RefuteAbove(n, what, cat(xs, d < 0 ? " < " : " <= ", ls), xs, x, ls, len, d);
    }

    static Term Zeroes() { return Term { true, Zero(), 0 }; }

    void RefuteSlice(SliceExpr *se, const Term &lent, const Term &lot, const Term &hit) {
        if (!Above(Zeroes(), lot) && !Above(lot, hit) && !Above(hit, lent)) return;
        auto len = cat(SourceText(se->obj), ".len");
        auto bound = [&](Node *b, bool fromend, string_view absent) {
            return !b ? string(absent) : fromend ? cat(len, " - ", SourceText(b)) : SourceText(b);
        };
        auto lo = bound(se->lo, se->lo_from_end, "0"), hi = bound(se->hi, se->hi_from_end, len);
        RefuteAbove(se, "slice", cat(lo, " >= 0"), "0", Zeroes(), lo, lot, 0) ||
            RefuteAbove(se, "slice", cat(lo, " <= ", hi), lo, lot, hi, hit, 0) ||
            RefuteAbove(se, "slice", cat(hi, " <= ", len), hi, hit, len, lent, 0);
    }

    // `/` or `%`, by `by`, just evaluated.
    void RefuteDivision(Node *n, TType op, Node *by) {
        if (mode != M_REFUTE || !by->exprtype || by->exprtype->kind != TY_INT) return;
        auto t = TermOf(by);
        if (!t.ok || !CmpAdmissible(t) || !Query(t.b, Zero(), SatSub(0, t.off)) ||
            !Query(Zero(), t.b, t.off)) return;
        CanOnlyFail(n, op == T_DIV || op == T_DIVEQ ? "division" : "remainder", [&] {
            return cat("`", SourceText(by), "` is always 0 at this point");
        });
    }

    // An operation that would leave the limited array at rn len long.
    void RefuteGrowth(Call *c, string_view what, Node *rn, const Term &len) {
        auto pid = PlaceOf(rn);
        auto cap = pid >= 0 ? places[pid].cap : -1;
        if (cap < 0 || !Above(len, Term { true, Zero(), cap })) return;
        CanOnlyFail(c, what, [&] {
            auto least = BoundsOf(len);
            return cat("the capacity of `", SourceText(rn), "` is ", cap, ", and it would hold ",
                       least.ok ? cat(least.lo == least.hi ? "" : "at least ", least.lo) : "more");
        });
    }

    // The first conjunct of the condition of assert c that is false whenever
    // those before it hold. A literal `false` says that c is there to fail.
    void RefuteAssert(Call *c, Node *cond) {
        Node *never = nullptr;
        string values;
        {
            TemporaryFacts holds(*this);
            function<void(Node *)> conjuncts = [&](Node *n) {
                if (auto b = Is<Binary>(n); b && b->op == T_ANDAND) {
                    conjuncts(b->left);
                    if (!never) conjuncts(b->right);
                } else if (!Is<BoolLit>(n) && !ProbeCondition(n, true) && ProbeCondition(n, false) &&
                           !Infeasible()) {
                    never = n;
                    values = FalseBy(n);
                } else {
                    CondFacts(n, true);
                }
            };
            conjuncts(cond);
        }
        if (never) CanOnlyFail(c, "assert", [&] {
            return cat("`", SourceText(never), "` is never so at this point", values);
        });
    }

    // The constants that make a comparison false, as AboveBy has them.
    string FalseBy(Node *n) {
        auto b = Is<Binary>(n);
        TType op;
        Term lt, rt;
        if (!b || !CmpTerms(b, true, op, lt, rt)) return {};
        auto ls = SourceText(b->left), rs = SourceText(b->right);
        auto above = [&] { return AboveBy(ls, lt, rs, rt, op == T_LT ? -1 : 0); };
        auto below = [&] { return AboveBy(rs, rt, ls, lt, op == T_GT ? -1 : 0); };
        switch (op) {
            case T_LT: case T_LTEQ: return above();
            case T_GT: case T_GTEQ: return below();
            case T_EQ: if (auto s = above(); !s.empty()) return s; return below();
            default:   return {};
        }
    }

    // By body walked in M_REFUTE, one feasible call of each function it
    // reaches. The null caller denotes the global initializers.
    map<FnSpec *, map<FnSpec *, Call *>> livecalls;

    // The body of each coroutine instance (RefuteAll).
    map<const CoroInst *, FnSpec *> resumes;

    // The functions that the call c of a builtin runs: a print's `format`
    // overloads, a thread's entry point, the coroutine a resume continues.
    template<typename F> void StartedBy(Call *c, F f) {
        if (c->builtin < 0) return;
        if (c->spec) f(c->spec);
        for (auto &fs : c->fmtspecs) f(fs.second);
        if (c->builtin != B_RESUME) return;
        auto t = c->ArgNodes()[0]->exprtype;
        if (t && t->kind == TY_REF) t = t->ref->sub;
        if (!t || t->kind != TY_STRUCT || !t->struc->inst) return;
        if (auto it = resumes.find(t->struc->inst->coro); it != resumes.end()) f(it->second);
    }

    void NoteLiveCall(Call *c) {
        small_vector<FnSpec *, 4> targets;
        if (c->builtin >= 0) StartedBy(c, [&](FnSpec *sp) { targets.push_back(sp); });
        else if (c->spec) targets.push_back(c->spec);
        for (auto d : c->dispatch) targets.push_back(d);
        auto &live = livecalls[judging];
        if (all_of(targets.begin(), targets.end(), [&](FnSpec *sp) { return live.count(sp); }) ||
            Infeasible()) return;
        for (auto sp : targets) live.emplace(sp, c);
    }

    // Whether a run may get to the body of sp: something other than a call
    // of it does, or a body that a run may get to calls it where it can run.
    // `callers` has the calls in bodies, one entry per call, and `seen` the
    // functions this was asked of on the way here. On success `path` names
    // a chain of feasible calls from the root to this specialization.
    bool Reached(FnSpec *sp, const map<FnSpec *, vector<FnSpec *>> &callers,
                 set<FnSpec *> &seen, vector<pair<FnSpec *, Call *>> &path) {
        if (!sp) return true;   // A global's initializer.
        if (!seen.insert(sp).second || sp->layoutcheck) return false;
        auto it = callers.find(sp);
        if (it == callers.end() || opaquesites.count(sp) || sp->sf->isexport ||
            sp->sf == ast.MainFunction())
            return true;
        for (auto from : it->second) {
            if (seen.count(from)) continue;
            if (livecalls.try_emplace(from).second && from) RunSpec(from);
            auto &live = livecalls[from];
            auto call = live.find(sp);
            if (call != live.end() && Reached(from, callers, seen, path)) {
                path.emplace_back(sp, call->second);
                return true;
            }
        }
        return false;
    }

    // A print supplies no facts about the output buffer. Whether its format
    // overload needs a check is known once the overload's body is judged.
    struct Render { Line line; FnSpec *caller, *format; vector<InlineBlock *> within; };
    vector<Render> renders;
    void RenderMeets(Call *c, FnSpec *sp) {
        if (mode == M_JUDGE && !checkfree.spans.empty() && clauses.count(sp))
            renders.push_back({ c->line, judging, sp, inlined });
    }

    // The check c of a conjunct where it stands: at the head of its own
    // function's body, or for one call in a copy of that body, or in front
    // of what the optimizer put in the place of a call.
    void JudgeRequirement(Call *c, bool ok) {
        if (!c->req->call.line) {
            auto it = clauses.find(judging);
            if (it == clauses.end() || mode != M_JUDGE) return;
            auto &checks = it->second.checks;
            for (size_t k = 0; k < checks.size(); k++) if (checks[k] == c) it->second.atentry[k] = ok;
            return;
        }
        // The call is in the text around the body it entered.
        auto within = inlined.size();
        if (within) {
            auto b = inlined.back()->body;
            size_t i = 0;
            while (i < b->stmts.size() && InlineArg(b->stmts[i])) i++;
            for (; i < b->stmts.size(); i++) {
                auto st = Is<Call>(b->stmts[i]);
                if (!st || !st->req) break;
                if (st == c) within--;
            }
        }
        if (mode != M_JUDGE) return;
        JudgeAbort(c, ok);
        JudgeAtCall(c->req->call, c->req, c->req->here, ok, within);
    }

    // States that the code here never runs, both as facts, which prove
    // anything, and for good, since a fact may be dropped again.
    void Never() {
        flow.dead = true;
        auto x = TmpBase();
        AddFactB(Zero(), x, 0);
        AddFactB(x, Zero(), -1);
    }

    // Whether no state meets the facts at hand: the code here never runs.
    bool Infeasible() {
        if (flow.dead) return true;
        auto cycle = false;
        auto z = Zero();
        DistsFrom(z, span(&z, 1), false, &cycle);
        if (cycle) return true;
        // A chain of equalities may force a difference that != ruled out.
        for (auto &e : flow.excluded)
            if (Dist(e.l, e.r) == e.c && Dist(e.r, e.l) == -e.c) return true;
        return false;
    }

    // Starts the walk of a body that runs at another time than the code
    // around it, and knows nothing of that but whether it is ever reached.
    // Returns the flow to go on with after it.
    Flow Afresh() {
        Flow inner;
        inner.dead = mode == M_REFUTE && Infeasible();
        std::swap(flow, inner);
        return inner;
    }

    // The initializers of `let` bools that are conditions over variables
    // that never change, which say the same wherever the bool is read
    // (M_REFUTE).
    map<const VarDef *, Node *> fixedconds;

    void NoteFixedCond(const VarDef *v, Node *init) {
        if (v->isvar || v->refwrite || !v->type || v->type->kind != TY_BOOL) return;
        function<bool(Node *)> fixed = [&](Node *n) {
            if (auto id = Is<Ident>(n))
                return id->genericint ||
                       (id->vdef && !id->vdef->isvar && !id->vdef->refwrite &&
                        id->vdef->type && id->vdef->type->kind != TY_REF);
            if (auto d = Is<Dot>(n)) {
                auto t = d->obj->exprtype;
                if (t && t->kind == TY_REF) t = t->ref->sub;
                return d->name == "len" && Is<Ident>(d->obj) && t && IsArrayKind(t, A_FIXED);
            }
            if (!Is<Binary>(n) && !Is<Unary>(n) && !Is<IntLit>(n) && !Is<BoolLit>(n)) return false;
            auto ok = true;
            n->Children([&](Node *ch) { ok = ok && fixed(ch); });
            return ok;
        };
        if (fixed(init)) fixedconds[v] = init;
    }

    bool HasClause(Call *c) const {
        return c->builtin < 0 && !c->fvbody && !clauses.empty() &&
               (clauses.count(c->spec) ||
                any_of(c->dispatch.begin(), c->dispatch.end(), [&](FnSpec *d) { return clauses.count(d); }));
    }

    // Whether M_REFUTE has anything to judge in the tree n.
    bool HasChecks(Node *n) const {
        auto any = false;
        if (auto c = Is<Call>(n)) {
            any = HasClause(c) || c->builtin == B_ASSERT || c->builtin == B_PUSH ||
                  c->builtin == B_APPEND || c->builtin == B_POP || c->builtin == B_POP_N ||
                  c->builtin == B_RESIZE || c->builtin == B_MOVE_FROM || c->builtin == B_FREE ||
                  c->builtin == B_CHUNK || c->builtin == B_QLIMIT;
        } else if (auto b = Is<Binary>(n)) {
            any = b->op == T_DIV || b->op == T_MOD;
        } else if (auto a = Is<Assign>(n)) {
            any = a->op == T_DIVEQ || a->op == T_MODEQ;
        } else if (auto ac = Is<AsCast>(n)) {
            any = IsIndexT(ac->totype);
        } else {
            any = Is<Index>(n) || Is<SliceExpr>(n);
        }
        if (!any) RunChildren(n, [&](Node *ch) { any = any || HasChecks(ch); });
        return any;
    }

    // Throws the operations and calls that can only fail, as the text of the
    // function they are in has it. This runs ahead of the optimizer,
    // which moves code between functions and drops what it finds dead, so
    // that the verdicts are the same at every level. Each specialization is
    // judged where the facts allow the operation to run. Returns what the
    // bodies do (`written`).
    static map<FnSpec *, Effects> RefuteAll(Ast &ast) {
        BCE b(ast);
        b.unoptimized = true;
        for (auto t : ast.alltypes)
            if (IsIndexT(t) && t->ix->arr) b.indexarrays.insert(t->ix->arr);
        b.FindClauses();
        for (auto g : ast.globals)
            if (g->defs.size() == 1 && g->inits.size() == 1) b.NoteFixedCond(g->defs[0], g->inits[0]);
        for (auto sp : ast.fnspecs) if (sp->coro && !sp->layoutcheck) b.resumes[sp->coro] = sp;
        map<FnSpec *, int> uses;
        for (auto sp : ast.fnspecs) if (sp->body) b.ScanCalls(sp->body, sp, uses);
        ast.ForEachRootTree([&](Node *n) { b.ScanCalls(n, nullptr, uses); });
        set<FnSpec *> visited;
        for (auto sp : ast.fnspecs) b.CalleesFirst(sp, visited);
        b.ComputeEffects();
        for (auto sp : ast.fnspecs) {
            if (!sp->body || (sp->promises.empty() && !b.HasChecks(sp->body))) continue;
            ast.CheckCancel();
            b.livecalls[sp];
            b.RunSpec(sp);
        }
        b.judging = nullptr;
        b.sized = b.weighing = false;
        b.SetupRootTrees();
        b.mode = M_REFUTE;
        ast.ForEachRootTree([&](Node *n) {
            b.flow = Flow {};
            b.Walk(n);
        });
        b.RefuseRefuted();
        if (!b.claimfails.empty()) throw b.ClaimError();
        return std::move(b.effects);
    }

    void RefuseRefuted() {
        if (refuted.empty()) return;
        map<FnSpec *, vector<FnSpec *>> callersof;
        for (auto sp : callees[nullptr]) callersof[sp].push_back(nullptr);
        for (auto from : ast.fnspecs)
            for (auto sp : callees[from]) callersof[sp].push_back(from);
        // A block called twice was copied twice.
        set<tuple<FnSpec *, int, int, int, string_view, string>> said;
        for (auto &[node, in, msg, unproven] : refuted) {
            auto l = node ? node->line : in->body->end;
            if (!node) l.col--;   // At its `}`.
            auto trace = node ? node->expansiontrace : string_view {};
            if (!said.insert({ in, l.fileidx, l.line, l.col, trace, msg }).second) continue;
            set<FnSpec *> seen;
            vector<pair<FnSpec *, Call *>> path;
            if (!Reached(in, callersof, seen, path) && !unproven) continue;
            claimfails.push_back({ l, {}, std::move(msg), {}, node });
            auto &related = claimfails.back().related;
            TypeCheck::AppendTrace(related, trace);
            auto nth = 0;
            for (auto it = path.rbegin(); it != path.rend(); ++it) {
                if (!TypeCheck::ShowFrame(related, ++nth, (int)path.size())) continue;
                auto [sp, at] = *it;
                TypeCheck::AppendTrace(related, at->expansiontrace);
                related.push_back(TypeCheck::Instantiation(ast, sp->sf, sp, at->line));
            }
        }
    }

    // Set for a walk of the bodies as the checker left them (RefuteAll).
    bool unoptimized = false;

    // Collects the clauses of all specializations, before any call is
    // judged.
    void FindClauses() {
        for (auto sp : ast.fnspecs) {
            if (!sp->body || !sp->sf->clause) continue;
            Clause cl;
            for (auto st : sp->body->stmts) {
                auto c = Is<Call>(st);
                if (!c || !c->req || c->req->call.line) break;
                cl.checks.push_back(c);
            }
            if (cl.checks.empty()) continue;
            cl.atentry.assign(cl.checks.size(), 0);
            cl.open.assign(cl.checks.size(), 0);
            clauses[sp] = std::move(cl);
        }
    }

    // Whether every call of sp has been judged, and nothing reaches it that
    // no call describes.
    bool CallsJudged(FnSpec *sp, const Clause &cl) const {
        auto n = nsites.find(sp);
        return !opaquesites.count(sp) && n != nsites.end() && (int)cl.sites.size() == n->second;
    }

    // Whether the check c at the head of a body stays for something other than
    // the calls judged.
    bool OpenEntry(Call *c) const {
        for (auto &[sp, cl] : clauses)
            if (find(cl.checks.begin(), cl.checks.end(), c) != cl.checks.end())
                return !CallsJudged(sp, cl);
        return true;
    }

    // With every call judged: a conjunct that all of them establish needs no
    // check in the body.
    void SettleClauses() {
        for (auto &[sp, cl] : clauses) {
            if (!sp->live) continue;
            auto known = CallsJudged(sp, cl);
            for (size_t k = 0; k < cl.checks.size(); k++)
                JudgeAbort(cl.checks[k], cl.atentry[k] || (known && !cl.open[k]));
        }
        for (auto &r : renders) {
            judging = r.caller;
            inlined = std::move(r.within);
            for (auto check : clauses.at(r.format).checks)
                if (!check->nobc) RefuseOpen(r.line, check->req, "", inlined.size());
        }
        judging = nullptr;
        inlined.clear();
    }

    // Records what this site proves about each target's interface bases,
    // as the meet with what earlier sites proved (see Sites). `ints` holds
    // each integer argument's term as sampled right after its evaluation,
    // which is the value the callee receives. Lengths are read from the
    // arguments' current state, which `moved` says a later argument changed.
    void RecordSite(Call *c, const vector<Node *> &an, const vector<Term> &ints,
                    const vector<Term> &slens, bool moved) {
        auto record = [&](FnSpec *sp) {
            auto &S = sites[sp];
            S.seen++;
            // A coroutine's own variables lie in its frame, which an argument
            // may name whole.
            auto unknown = moved || !judging || judging->sf->iscoro;
            for (size_t j = 1; j < sp->params.size(); j++)
                for (size_t i = 0; i < j; i++) {
                    auto it = sp->params[i]->type, jt = sp->params[j]->type;
                    if (!it || !jt || !IsRefOrSlice(it) || !IsRefOrSlice(jt)) continue;
                    if (unknown || j >= an.size() || !ArgsApart(an[i], an[j]))
                        S.overlap.insert({ (int)i, (int)j });
                }
            if (!S.viable) return;
            auto &bases = InterfaceOf(sp).bases;
            auto n = (int)bases.size();
            if (n <= 1 || an.size() < sp->params.size()) { S.viable = false; return; }
            if (S.c.empty()) S.c.assign(n * n, INT64_MIN);
            vector<Term> terms(n);
            terms[0] = Term { true, Zero(), 0 };
            for (auto k = 1; k < n; k++) {
                auto [islen, j] = bases[k];
                terms[k] = islen ? (moved ? Term {} : ArgLenTerm(an[j], slens[j])) : ints[j];
            }
            auto anyfinite = false;
            vector<Base> to;
            to.reserve(n - 1);
            for (auto x = 0; x < n; x++) {
                to.clear();
                if (terms[x].ok)
                    for (auto y = 0; y < n; y++)
                        if (y != x && terms[y].ok) to.push_back(terms[y].b);
                auto d = to.empty() ? small_vector<int64_t, 4> {} : DistsFrom(terms[x].b, to);
                size_t next = 0;
                for (auto y = 0; y < n; y++) {
                    if (y == x) continue;
                    auto &cell = S.c[x * n + y];
                    auto cv = terms[x].ok && terms[y].ok ? d[next++] : INF;
                    // `bx <= by + d` for the bases is `X - offx <= Y - offy + d`.
                    if (cv != INF) cv = SatAdd(cv, SatSub(terms[x].off, terms[y].off));
                    if (cv > cell) cell = cv;
                    if (cell != INF) anyfinite = true;
                }
            }
            if (!anyfinite) S.viable = false;
        };
        if (c->spec) record(c->spec);
        for (auto d : c->dispatch) record(d);
    }

    // Grants a specialization, at entry, what all of its call sites proved
    // about its parameters -- once every site has been analyzed, and only
    // when nothing reaches it any other way.
    void SeedEntryFacts(FnSpec *sp) {
        if (!SitesKnown(sp)) return;
        auto &S = sites[sp];
        if (!S.viable) return;
        auto &bases = InterfaceOf(sp).bases;
        auto n = (int)bases.size();
        vector<Base> bs(n);
        vector<bool> ok(n, true);
        bs[0] = Zero();
        for (auto k = 1; k < n; k++) {
            auto [islen, j] = bases[k];
            auto p = sp->params[j];
            if (islen) {
                auto pid = PlaceOfVar(p);
                ok[k] = pid >= 0;
                if (pid >= 0) bs[k] = LenBase(pid);
            } else {
                bs[k] = VarBase(p);
            }
        }
        for (auto x = 0; x < n; x++)
            for (auto y = 0; y < n; y++) {
                auto cv = S.c[x * n + y];
                if (x != y && ok[x] && ok[y] && cv != INF && cv != INT64_MIN)
                    AddFactB(bs[x], bs[y], cv);
            }
    }

    // ------------------------------------------------------------------
    // Variable writes: shifts, sets, and invariant recording.

    void RecordShift(VarDef *v, int64_t c) {
        auto cp = CandOf(v);
        if (!cp) return;
        auto &st = *cp;
        auto [lo, hi] = IntRange(v->type->intstorage);
        auto room = v->type->intstorage == IS_I64 && RoomBeside(VarBase(v), c);
        if (c > 0) {
            auto nowrap = room || Query(VarBase(v), Zero(), SatSub(hi, c));   // v <= hi - c.
            st.wrapfree = st.wrapfree && nowrap;
            st.ge0 = st.ge0 && nowrap;
            for (auto pit = st.le.begin(); pit != st.le.end();)
                if (Query(VarBase(v), LenBase(pit->first), SatSub(pit->second, c))) ++pit;
                else pit = st.le.erase(pit);
        } else if (c < 0) {
            auto nowrap = room || Query(Zero(), VarBase(v), SatSub(c, lo));   // v >= lo - c.
            st.wrapfree = st.wrapfree && nowrap;
            st.ge0 = st.ge0 && Query(Zero(), VarBase(v), c);          // v >= -c.
            if (!nowrap) st.le.clear();
        }
    }

    void RecordSet(VarDef *v, const Term &t, bool isdecl) {
        auto cp = CandOf(v);
        if (!cp) return;
        auto &st = *cp;
        // A term that may have wrapped says nothing about the value.
        auto exact = NoWrap(t, v->type->intstorage);
        // The declaration's value decides how far above len(P) the bound
        // sits: `var j = 1` before a loop that strides j up to `j + 4 <=
        // len` stays within len + 1, and a value below len, such as a masked
        // index, can keep strictly below it, which bounds an index by
        // itself.
        if (isdecl && !st.declseen) {
            vector<pair<int, int64_t>> le;
            for (auto [pid, c] : st.le) {
                auto d = exact ? Dist(t.b, LenBase(pid)) : INF;
                if (d == INF) continue;
                auto need = SatAdd(d, t.off);
                if (!SmallOff(need)) continue;
                le.push_back({ pid, std::max<int64_t>(need, 0) });
                if (need < 0) le.push_back({ pid, -1 });
            }
            st.le = std::move(le);
        }
        if (isdecl) st.declseen = true;
        st.ge0 = st.ge0 && exact && Query(Zero(), t.b, t.off);
        for (auto pit = st.le.begin(); pit != st.le.end();)
            if (exact && Query(t.b, LenBase(pit->first), SatSub(pit->second, t.off))) ++pit;
            else pit = st.le.erase(pit);
    }

    // Which way a plain assignment moves v, measured against v's value just
    // before it. A term that may have wrapped says nothing about the value.
    void RecordSetDir(VarDef *v, const Term &t) {
        auto cp = CandOf(v);
        if (!cp) return;
        auto &st = *cp;
        auto exact = t.ok && NoWrap(t, v->type->intstorage);
        st.setdec = st.setdec && exact && Query(t.b, VarBase(v), SatSub(0, t.off));   // e <= v.
        st.setinc = st.setinc && exact && Query(VarBase(v), t.b, t.off);              // v <= e.
    }

    // Re-assert granted axioms as stored facts so a shift transports them.
    void Materialize(VarDef *v) {
        if (mode != M_JUDGE) return;
        auto vb = VarBase(v);
        if (Ge0(v)) AddFactB(Zero(), vb, 0);
        auto it = lelen.find(v);
        if (it != lelen.end())
            for (auto [pid, c] : it->second)
                if (LeLenHolds(vb, v, pid)) AddFactB(vb, LenBase(pid), c);
    }

    // Whether the granted `v <= len(P) + c` holds of v's base vb. Every
    // write of v placed its value so against P's length then, and P only
    // grows after, so it holds of any value v had, unless the body re-binds
    // P: then only of v's current value, where a write placed it since P's
    // last rebind (RebindKill). That is how a probe index declared in an
    // inlined body keeps its bound in each iteration of the caller's loop,
    // which binds the body's slice parameter anew. A path on which v never had
    // a value has no fact about it, and must not ask for one (BumpVar, Meet).
    bool LeLenHolds(const Base &vb, VarDef *v, int pid) {
        if (!rebound.count(pid)) return true;
        auto &st = flow.lestated;
        return vb == VarBase(v) && std::binary_search(st.begin(), st.end(), VarId(v));
    }

    // Whether base + off is the value computed at storage s, rather than one
    // a release build wrapped around. Facts are clamped to CCAP, so a bound
    // at the clamp is no bound at all for a 64-bit value.
    bool NoWrap(const Term &t, IntStorage s) {
        if (!t.ok || !t.off || t.b.kind == BK_ZERO) return t.ok;
        auto [lo, hi] = IntRange(s);
        hi = std::min(hi, CCAP - 1);
        lo = std::max(lo, 1 - CCAP);
        if (t.off > 0 ? Query(t.b, Zero(), SatSub(hi, t.off)) : Query(Zero(), t.b, SatSub(t.off, lo)))
            return true;
        return s == IS_I64 && RoomBeside(t.b, t.off);
    }

    // Whether the facts place b at least c below the value of a variable or
    // a length (c > 0), or at least -c above one (c < 0). Such a value is an
    // i64 itself, so an i64 b can take the step c without wrapping: `k < n`
    // leaves room for `k + 1` whatever n is, which no constant bound says of
    // a 64-bit value (facts are clamped to CCAP).
    bool RoomBeside(const Base &b, int64_t c) {
        if (!c) return true;
        small_vector<Base, 8> to;
        for (auto &f : flow.facts)
            for (auto x : { f.l, f.r }) {
                if ((x.kind != BK_VAR && x.kind != BK_LEN) || x == b) continue;
                if (std::find(to.begin(), to.end(), x) == to.end()) to.push_back(x);
            }
        if (to.empty()) return false;
        auto d = DistsFrom(b, span<const Base>(to.data(), to.size()), c < 0);
        for (auto x : d)
            if (x != INF && x <= (c > 0 ? -c : c)) return true;
        return false;
    }

    void ShiftCore(VarDef *v, int64_t c) {
        if (!SmallOff(c)) { BumpVar(v, false); return; }
        auto [lo, hi] = IntRange(v->type->intstorage);
        auto ok = c > 0 ? Query(VarBase(v), Zero(), SatSub(hi, c))
                        : Query(Zero(), VarBase(v), SatSub(c, lo));
        if (!ok && v->type->intstorage == IS_I64) ok = RoomBeside(VarBase(v), c);
        if (!ok) { BumpVar(v); return; }
        Materialize(v);
        // The base keeps its generation and is reinterpreted as the new value
        // (every fact mentioning it shifts below), so any memoized term built
        // on it must not be reused past this point.
        nextgen++;
        auto vb = VarBase(v);
        for (auto &f : flow.facts) {
            auto l = f.l == vb, r = f.r == vb;
            if (l == r) continue;
            f.c = SatAdd(f.c, l ? c : -c);
        }
        // An excluded difference must stay exact: never clamp it.
        for (auto &e : flow.excluded) {
            if (e.l == vb) e.c += c;
            if (e.r == vb) e.c -= c;
        }
        erase_if(flow.excluded, [](const Exclusion &e) { return e.c <= -CCAP || e.c >= CCAP; });
        Changed();
        for (auto &l : flow.lins)
            if (l.x.b == vb) l.x.off = SatSub(l.x.off, c);
        erase_if(flow.lins, [](const Lin &l) { return !SmallOff(l.x.off); });
    }

    void ShiftWrite(VarDef *v, int64_t c) {
        NoteInt(OwnerTarget(v));
        if (mode == M_RECORD) RecordShift(v, c);
        if (mode == M_KILLS) { BumpVar(v); return; }
        if (c == 0) return;
        ShiftCore(v, c);
    }

    // A declaration starts the variable over, so only a plain assignment
    // bridges the generations of a monotone one.
    void SetWrite(VarDef *v, Node *rhs, bool isdecl) {
        NoteInt(OwnerTarget(v));
        auto t = mode == M_KILLS ? Term {} : TermOf(rhs);
        if (mode == M_RECORD) {
            if (t.ok && t.b == VarBase(v)) RecordShift(v, t.off);
            else RecordSet(v, t, isdecl);
            if (!isdecl) RecordSetDir(v, t);
        }
        if (mode == M_KILLS) { BumpVar(v, !isdecl); return; }
        if (t.ok && t.b == VarBase(v)) { ShiftCore(v, t.off); return; }
        BumpVar(v, !isdecl);
        if (NoWrap(t, v->type->intstorage)) {
            auto nb = VarBase(v);
            AddFactB(nb, t.b, t.off);
            AddFactB(t.b, nb, SatSub(0, t.off));
        }
        if (mode == M_JUDGE) StateLeLen(v);
    }

    // A value the facts place below each re-bindable length v is granted
    // to stay below states those bounds anew, past any earlier rebind
    // (LeLenHolds). Shifts and steps keep what was stated: the recording
    // walk proved they keep v within every granted bound.
    void StateLeLen(VarDef *v) {
        auto it = lelen.find(v);
        if (it == lelen.end()) return;
        auto &st = flow.lestated;
        auto id = VarId(v);
        auto at = std::lower_bound(st.begin(), st.end(), id);
        if (at != st.end() && *at == id) st.erase(at);
        Changed();
        auto vb = VarBase(v);
        for (auto [pid, c] : it->second)
            if (rebound.count(pid) && !Query(vb, LenBase(pid), c)) return;
        st.insert(std::lower_bound(st.begin(), st.end(), id), id);
        Changed();
    }

    // The operator a compound assignment applies, for those whose result
    // has a term (TermOf); T_ASSIGN for any other.
    static TType CompoundOp(TType op) {
        switch (op) {
            case T_PLUSEQ:  return T_PLUS;
            case T_MINUSEQ: return T_MINUS;
            case T_MULEQ:   return T_MUL;
            case T_DIVEQ:   return T_DIV;
            case T_MODEQ:   return T_MOD;
            case T_ANDEQ:   return T_BITAND;
            case T_SHLEQ:   return T_SHL;
            case T_SHREQ:   return T_SHR;
            default:        return T_ASSIGN;
        }
    }

    // `v op rhs` for the compound assignment `v op= rhs`, which a plain
    // assignment's rules then read: one node per assignment, so that terms
    // derived from it are memoized like any other operand's.
    map<Assign *, Binary *> compoundsums;
    Binary *CompoundSum(Assign *a) {
        auto &bin = compoundsums[a];
        if (!bin) {
            bin = ast.New<Binary>(a->line, CompoundOp(a->op), a->lval, a->rhs);
            bin->exprtype = a->lval->exprtype;
        }
        return bin;
    }

    void VarKillWrite(VarDef *v) {
        if (IntBaseVar(v)) NoteInt(OwnerTarget(v));
        if (mode == M_RECORD) RecordSet(v, Term {}, false);
        BumpVar(v, false);
    }

    // A variable whose value is a base (TermOf), so that every write of it
    // has to reach the facts: a machine integer, a u64 of an index type, or
    // a local u64 proven to stay within [0, i64.max].
    bool IntBaseVar(VarDef *v) const {
        return v && (MachineInt(v->type) || (IsIndexT(v->type) && !v->type->ix->opt) ||
                     u64ok.count(v));
    }

    // ------------------------------------------------------------------
    // Unit steps: `v += s` with s always 0 or 1, the counter of a branchless
    // partition or compaction (`lt += if less { 1 } else { 0 }`).

    // An expression whose value is 0 or 1 whichever way it goes: the
    // literals, and a branch all of whose arms are such.
    static bool InUnit(Node *n) {
        if (auto lit = Is<IntLit>(n)) return !lit->uns && (lit->val == 0 || lit->val == 1);
        if (auto bl = Is<Block>(n)) return bl->stmts.empty() && bl->tail && InUnit(bl->tail);
        if (auto ie = Is<IfExpr>(n)) return ie->elseb && InUnit(ie->thenb) && InUnit(ie->elseb);
        return false;
    }

    // Whether evaluating n can assign v, as one of its writes or by
    // declaring it anew.
    static bool WritesVar(Node *n, VarDef *v) {
        if (!n) return false;
        if (auto a = Is<Assign>(n)) {
            auto id = Is<Ident>(a->lval);
            if (id && id->vdef == v) return true;
        } else if (auto inc = Is<IncDec>(n)) {
            auto id = Is<Ident>(inc->lval);
            if (id && id->vdef == v) return true;
        } else if (auto vd = Is<VarDecl>(n)) {
            for (auto d : vd->defs) if (d == v) return true;
        }
        auto found = false;
        RunChildren(n, [&](Node *ch) { found = found || WritesVar(ch, v); });
        return found;
    }

    static bool IsUnitStep(Assign *a, VarDef *v) {
        return a->op == T_PLUSEQ && !a->pointee && InUnit(a->rhs) && !WritesVar(a->rhs, v);
    }

    // The most writes to v one execution of n can make, where each is a unit
    // step or `v++`; INF if any write is something else, or sits in a loop
    // or a function value of n, which may run it any number of times.
    static int64_t StepsOf(Node *n, VarDef *v) {
        if (!n) return 0;
        if (auto a = Is<Assign>(n)) {
            auto id = Is<Ident>(a->lval);
            if (id && id->vdef == v) return IsUnitStep(a, v) ? 1 : INF;
        } else if (auto inc = Is<IncDec>(n)) {
            auto id = Is<Ident>(inc->lval);
            if (id && id->vdef == v) return inc->op == T_INC ? 1 : INF;
        } else if (auto vd = Is<VarDecl>(n)) {
            for (auto d : vd->defs) if (d == v) return INF;
        } else if (Is<While>(n) || Is<LoopExpr>(n) || Is<ForLoop>(n) || Is<FunVal>(n)) {
            return WritesVar(n, v) ? INF : 0;
        } else if (auto ie = Is<IfExpr>(n)) {
            return SatAdd(StepsOf(ie->cond, v),
                          std::max(StepsOf(ie->thenb, v), StepsOf(ie->elseb, v)));
        } else if (auto me = Is<MatchExpr>(n)) {
            int64_t arms = 0;
            for (auto &arm : me->arms) arms = std::max(arms, StepsOf(arm.body, v));
            return SatAdd(StepsOf(me->scrutinee, v), arms);
        }
        // A checked callback body can write a surrounding counter even when
        // its enclosing function was inlined. A fill can run its default
        // initializer repeatedly (Call::BceWalk).
        if (auto c = Is<Call>(n); c && (WritesVar(c->fvbody, v) || WritesVar(c->defaultinit, v)))
            return INF;
        int64_t s = 0;
        RunChildren(n, [&](Node *ch) { s = SatAdd(s, StepsOf(ch, v)); });
        return s;
    }

    // `v += s` for a unit step s: as a shift by 1 for the invariants (the
    // worst case for wrapping and for `v <= len`), and otherwise a new value
    // between the old one and one more, where that cannot wrap.
    void StepWrite(VarDef *v) {
        NoteInt(OwnerTarget(v));
        if (mode == M_RECORD) RecordShift(v, 1);
        if (mode == M_KILLS) { BumpVar(v); return; }
        auto hi = IntRange(v->type->intstorage).second;
        auto nowrap = Query(VarBase(v), Zero(), SatSub(hi, 1)) ||
                      (v->type->intstorage == IS_I64 && RoomBeside(VarBase(v), 1));
        auto old = VarBase(v);
        BumpVar(v, false);
        if (!nowrap) return;
        auto nw = VarBase(v);
        AddFactB(old, nw, 0);
        AddFactB(nw, old, 1);
    }

    // The variables a counted loop's body steps by at most one per
    // iteration, which a for loop ties to its index (ForLoop::BceWalk).
    vector<VarDef *> StepCounters(Node *body) {
        vector<VarDef *> written;
        function<void(Node *)> scan = [&](Node *n) {
            if (!n) return;
            Ident *id = nullptr;
            if (auto a = Is<Assign>(n)) id = Is<Ident>(a->lval);
            else if (auto inc = Is<IncDec>(n)) id = Is<Ident>(inc->lval);
            if (id && id->vdef && std::find(written.begin(), written.end(), id->vdef) == written.end())
                written.push_back(id->vdef);
            RunChildren(n, scan);
        };
        scan(body);
        vector<VarDef *> out;
        for (auto v : written)
            if (IntBaseVar(v) && !v->captured && !v->isglobal && !addrof.count(v) &&
                StepsOf(body, v) <= 1)
                out.push_back(v);
        return out;
    }

    // The most elements one execution of n can push onto place pid; INF if it
    // may grow in any other way, or in a loop or a function value of n.
    int64_t PushesOf(Node *n, int pid) {
        if (!n) return 0;
        set<int> bumps;
        SummarizeInto(n, bumps);
        if (!bumps.count(pid)) return 0;
        if (auto c = Is<Call>(n); c && c->builtin == B_PUSH) {
            auto an = c->ArgNodes();
            auto to = an.size() == 2 ? PlaceOf(an[0]) : -1;
            return to >= 0 && (to == pid || BoundArrPlace(to) == pid) && !PushesOf(an[1], pid) ? 1 : INF;
        }
        if (auto ie = Is<IfExpr>(n))
            return SatAdd(PushesOf(ie->cond, pid),
                          std::max(PushesOf(ie->thenb, pid), PushesOf(ie->elseb, pid)));
        if (auto me = Is<MatchExpr>(n)) {
            int64_t arms = 0;
            for (auto &arm : me->arms) arms = std::max(arms, PushesOf(arm.body, pid));
            return SatAdd(PushesOf(me->scrutinee, pid), arms);
        }
        if (!Is<Block>(n) && !Is<InlineBlock>(n) && !Is<EarlyBlock>(n)) return INF;
        int64_t s = 0;
        RunChildren(n, [&](Node *ch) { s = SatAdd(s, PushesOf(ch, pid)); });
        return s;
    }

    // The arrays n pushes onto.
    vector<int> PushedIn(Node *n) {
        vector<int> to;
        function<void(Node *)> scan = [&](Node *n) {
            if (!n) return;
            if (auto c = Is<Call>(n); c && c->builtin == B_PUSH) {
                auto pid = PlaceOf(c->ArgNodes()[0]);
                for (auto p : { pid, BoundArrPlace(pid) })
                    if (p >= 0 && std::find(to.begin(), to.end(), p) == to.end()) to.push_back(p);
            }
            RunChildren(n, scan);
        };
        scan(n);
        return to;
    }

    // ------------------------------------------------------------------
    // Lvalue chains (for kill targeting).

    enum ChainKind { CH_OK, CH_INDEX, CH_FAIL };
    struct Chain {
        ChainKind kind = CH_FAIL;
        VarDef *root = nullptr;
        bool anycross = false, rootonlycross = false;
    };

    // A chain of fields down to its root variable. A field read on the way
    // that holds a reference crosses into wherever that points
    // (ReadsStoredRef); the field the chain ends in is the slot written, and
    // a root reference variable's own crossing names the storage it points
    // into, as for a place through it (PlaceFor).
    Chain ChainOf(Node *n) {
        Chain ch;
        auto midcross = false;
        for (auto cur = n;;) {
            if (auto id = Is<Ident>(cur)) {
                ch.root = id->vdef;
                if (!ch.root) return ch;
                auto rootref = ch.root->type && ch.root->type->kind == TY_REF;
                ch.anycross = midcross || rootref;
                ch.rootonlycross = rootref && !midcross;
                ch.kind = CH_OK;
                return ch;
            }
            if (auto d = Is<Dot>(cur); d && d->fieldidx >= 0) {
                if (cur != n && ReadsStoredRef(d)) midcross = true;
                cur = d->obj;
                continue;
            }
            if (Is<Index>(cur)) { ch.kind = CH_INDEX; return ch; }
            return ch;
        }
    }

    void PointeeWriteKill(Node *lval, TypeExpr *pt) {
        // A slice stored through a reference to one replaces the slice its
        // slot holds; what that slice viewed is not written.
        auto slice = pt && pt->kind == TY_SLICE;
        int tk = UK_OPAQUE;
        VarDef *tu = nullptr;
        if (auto id = Is<Ident>(lval); id && id->vdef) {
            auto [k, u] = UltOf(id->vdef, slice);
            tk = k;
            tu = u;
        }
        if (tk == UK_STATIC) return;   // Static data is never writable.
        if (slice) {
            SlotWriteKill(tk, tu);
            return;
        }
        // A value holding no length and no reference changes no length
        // where it lands, whatever else it overwrites.
        if (HoldsLen(pt, true)) StorageWriteKill(tk, tu, nullptr);
        if (pt && pt->kind == TY_INT) {
            if (tk == UK_OWNED) {
                if (tu->type && tu->type->kind == TY_INT) {
                    NoteInt(OwnerTarget(tu));
                    // No invariant candidate has its address taken, which a
                    // reference to it needs, but should one have, this write
                    // of a value unknown here ends its invariant.
                    if (mode == M_RECORD) RecordSet(tu, Term {}, false);
                    BumpVar(tu, false);
                }
            } else {
                NoteInt(UltTarget(tk, tu));
                for (auto v : intvars) if (Reach(v)) BumpVar(v, false);
            }
        }
    }

    // A write to a non-Ident, non-reference lvalue (a field or element path):
    // kills what an element store or a field store can change or redirect.
    void CompoundLvalWriteKill(Node *lval) {
        auto lt = lval->exprtype;
        // A value stored in or into an element changes a length only if it holds
        // one, which only a reference into the element measures, and redirects
        // what such a reference reads through the element only if it holds a
        // reference.
        auto elemwrite = [&] {
            if (HoldsLen(lt)) ElementLvalKill(lval);
            if (HoldsRef(lt)) {
                auto [k, u] = ChainUlt(lval, true);
                RefSlotWriteKill(k, u, nullptr);
            }
        };
        if (Is<Index>(lval)) return elemwrite();
        if (lt && !HoldsLen(lt, true)) return;   // Nor can a field write of a value without one.
        auto ch = ChainOf(lval);
        if (ch.kind == CH_INDEX) return elemwrite();
        if (ch.kind == CH_FAIL || !ch.root) {
            StorageWriteKill(UK_OPAQUE, nullptr, nullptr);
            return;
        }
        if (!ch.anycross) {
            StorageWriteKill(UK_OWNED, ch.root, ch.root);
        } else if (ch.rootonlycross) {
            auto [k, u] = UltOf(ch.root);
            if (k != UK_STATIC) StorageWriteKill(k, u, ch.root);
            else RebindKill(ch.root);
        } else {
            StorageWriteKill(UK_OPAQUE, nullptr, ch.root);
        }
    }

    // ------------------------------------------------------------------
    // Judging.

    void RecordLine(Line l, bool elided) {
        auto &e = lineout[{ l.fileidx, l.line }];
        if (elided) e.first++;
        else e.second++;
    }

    void JudgeIndex(Index *ix, const Term &lent) {
        if (mode == M_KILLS) return;
        auto it = TermOf(ix->idx);
        auto proven = [&] {
            return lent.ok && it.ok && Query(Zero(), it.b, it.off) &&
                   Query(it.b, lent.b, SatSub(SatSub(lent.off, it.off), 1));
        };
        // A probed operand runs no checks, so none completes to state facts.
        if (probing) {
            if (!proven() && !IndexInRangeByType(ix)) probefail = true;
            return;
        }
        if (mode == M_JUDGE) {
            idxtotal++;
            auto ok = ix->nobc || proven();
            if (ok) { ix->nobc = true; idxelided++; }
            RecordLine(ix->line, ok);
            if (!ok) KeptWhere(ix, [&] { return KeptWhy(ix->idx, ix->obj, it, lent, -1); });
        } else if (mode == M_REFUTE) {
            if (proven()) ix->nobc = true;
            RefuteRange(ix, "index", ix->idx, it, [&] { return SourceText(ix->obj); }, lent, -1);
        }
        CheckedFacts(it, lent, -1);
    }

    Term IndexLength(TypeExpr *t) {
        auto at = t->ix->arr ? t->ix->arr->type : nullptr;
        if (at && IsArrayKind(at, A_FIXED) && at->arr->size >= 0)
            return Term { true, Zero(), at->arr->size };
        auto pit = ixpid.find(t->ix->arr);
        if (pit != ixpid.end() && pit->second >= 0)
            return Term { true, LenBase(pit->second), 0 };
        return {};
    }

    // A conversion into an index or bound type (§3.11): the check `a[x]`
    // would make, or for a bound, that x <= a.len.
    bool InIndexRange(TypeExpr *t, const Term &xt, const Term &lent) {
        auto slack = t->ix->upto ? 0 : -1;
        return lent.ok && xt.ok && Query(Zero(), xt.b, xt.off) &&
               Query(xt.b, lent.b, SatAdd(SatSub(lent.off, xt.off), slack));
    }

    void JudgeIndexCast(AsCast *ac) {
        if (mode == M_KILLS) return;
        auto t = ac->totype;
        auto lent = IndexLength(t);
        auto slack = t->ix->upto ? 0 : -1;
        auto xt = TermOf(ac->child);
        auto proven = [&] { return InIndexRange(t, xt, lent); };
        if (probing) {
            if (!proven()) probefail = true;
            return;
        }
        if (mode == M_JUDGE) {
            idxtotal++;
            auto ok = ac->nobc || proven();
            if (ok) { ac->nobc = true; idxelided++; }
            RecordLine(ac->line, ok);
            if (!ok) KeptWhere(ac, [&] { return KeptWhy(ac->child, nullptr, xt, lent, slack, t); });
        } else if (mode == M_REFUTE && t->ix->arr) {
            if (proven()) ac->nobc = true;
            RefuteRange(ac, "conversion", ac->child, xt, [&] { return t->ix->arr->name; }, lent, slack);
        }
        CheckedFacts(xt, lent, slack);
    }

    // The outcome for the other checks of an operation: `ok`, that none of
    // them can fail (Call::nobc).
    void JudgeAbort(Call *c, bool ok) {
        JudgeAbort(c, ok, nullptr, [] { return string(); });
    }
    template<typename Explain> void JudgeAbort(Call *c, bool ok, const char *kind, Explain why) {
        if (mode == M_REFUTE && ok) c->nobc = true;
        if (mode != M_JUDGE || probing) return;
        ok = ok || c->nobc || Infeasible();
        if (!ok && kind) WhyMay(c, kind, why);
        abtotal++;
        if (ok) { c->nobc = true; abelided++; }
        auto &e = abortout[{ c->line.fileidx, c->line.line }];
        if (ok) e.first++;
        else e.second++;
    }

    // What is not shown of an operation that may abort, by where it is and
    // the kind of its check, for RefuseAborts.
    map<tuple<int, int, int, string_view>, string> maywhys;
    template<typename Explain> void WhyMay(Node *n, const char *kind, Explain why) {
        if (abortfree.spans.empty() || mode != M_JUDGE || probing) return;
        maywhys.try_emplace({ n->line.fileidx, n->line.line, n->line.col, kind }, why());
    }
    static string WhyMay(string_view kind) {
        if (kind == AB_INDEX) return "nothing shows that the index is inside the array";
        if (kind == AB_SLICE) return "nothing shows that the slice is inside the array";
        if (kind == AB_CONVERSION) return "nothing shows that the value is inside the index type's array";
        if (kind == AB_ASSERT) return "nothing shows that the `assert` holds";
        if (kind == AB_ABORT) return "nothing shows that this `abort` is never reached";
        if (kind == AB_CAPACITY) return "nothing shows that the limited array has the capacity";
        if (kind == AB_LENGTH) return "nothing shows that the length is one that fits here";
        if (kind == AB_POP) return "nothing shows that the array holds an element";
        if (kind == AB_POPN) return "nothing shows that the array holds as many elements";
        if (kind == AB_RESIZE) return "nothing shows that `resize` allows the length";
        if (kind == AB_DIVISION) return "nothing shows that the divisor is not 0";
        if (kind == AB_RELATIVE)
            return "a relative reference of fewer than 64 bits is checked where it is stored, for "
                   "the largest stack reservation";
        if (kind == AB_CHUNK) return "nothing shows that the chunk is one the array has";
        if (kind == AB_POOL) return "that the slice is one of the pool's is checked when this runs";
        if (kind == AB_RESUME)
            return "that the coroutine has not finished, and accepts what it is resumed with, is "
                   "checked at each resume, that of a call of a `coro fn` too";
        if (kind == AB_RESULT) return "`result` checks that the coroutine has finished";
        if (kind == AB_THREAD) return "the thread or the queue's limit is checked when this runs";
        if (kind == AB_WAIT) return "`qget` waits for as long as no other thread puts a value";
        return "what is called here makes a check of its own";
    }

    // Refuses, for the functions declared abortfree, the places where the C
    // of the program may abort (CodeGen::abortsites). A bounds check that
    // this pass kept is refused already, as a checkfree function's.
    void RefuseAborts(const vector<AbortSite> &aborts) {
        set<pair<int, int>> bounds;
        for (auto &f : claimfails) bounds.insert({ f.line.fileidx, f.line.line });
        for (auto &s : aborts) {
            string_view kind = s.kind;
            auto l = s.line;
            if ((kind == AB_INDEX || kind == AB_SLICE || kind == AB_CONVERSION) &&
                bounds.count({ l.fileidx, l.line })) continue;
            RefuseKept(abortfree, l, s.in, kind == AB_WAIT ? "may wait without end" : "may abort", [&] {
                auto it = maywhys.find({ l.fileidx, l.line, l.col, kind });
                return it == maywhys.end() ? WhyMay(kind) : it->second;
            });
        }
    }

    // Whether t lies in [0, the capacity of the limited array at rn].
    bool WithinCap(Node *rn, const Term &t) {
        auto pid = PlaceOf(rn);
        auto cap = pid >= 0 ? places[pid].cap : -1;
        return cap >= 0 && t.ok && CmpAdmissible(t) && Query(t.b, Zero(), SatSub(cap, t.off));
    }

    // Whether the limited array at rn, of length len, has room for n more.
    bool RoomFor(Node *rn, const Term &len, const Term &n) {
        auto pid = PlaceOf(rn);
        auto cap = pid >= 0 ? places[pid].cap : -1;
        if (cap < 0 || !len.ok || !n.ok) return false;
        auto li = BoundsOf(len), ni = BoundsOf(n);
        return li.ok && ni.ok && SatAdd(li.hi, ni.hi) <= cap;
    }

    // The least a + b can be, both of them at least 0.
    Term LeastSum(const Term &a, const Term &b) {
        auto least = [&](const Term &t) {
            auto d = t.ok ? Dist(Zero(), t.b) : INF;
            return d == INF ? int64_t(0) : std::max(SatSub(t.off, d), int64_t(0));
        };
        return Term { true, Zero(), SatAdd(least(a), least(b)) };
    }

    // What is not shown of a limited array that has to take `more`.
    string WhyFull(Node *rn, const string &more) {
        auto pid = PlaceOf(rn);
        auto cap = pid >= 0 ? places[pid].cap : -1;
        return cat("nothing shows ", more, " <= ", cap < 0 ? "its capacity" : cat(cap));
    }

    static bool IsLimited(Node *rn) {
        auto t = rn->exprtype;
        if (t && t->kind == TY_REF) t = t->ref->sub;
        return t && t->kind == TY_ARRAY && t->arr->akind == A_LIMITED;
    }

    // ------------------------------------------------------------------
    // checkfree: why a check stayed, in the terms of the analysis's known
    // limits (docs/implementation.md §9.1).

    string ExprText(Node *n) {
        string s;
        dumpwritten = true;
        n->Dump(s, 0);
        dumpwritten = false;
        return s;
    }

    // Code behind a statement that never goes on to it: none of its checks
    // can fail.
    void NeverRuns(Node *n) {
        if (!n) return;
        if (auto ix = Is<Index>(n)) ix->nobc = true;
        else if (auto se = Is<SliceExpr>(n)) se->nobc = true;
        else if (auto ac = Is<AsCast>(n)) ac->nobc = true;
        else if (auto bn = Is<Binary>(n)) bn->safediv = true;
        else if (auto a = Is<Assign>(n)) a->safediv = true;
        else if (auto c = Is<Call>(n)) c->nobc = c->nobc || !c->req;
        RunChildren(n, [&](Node *ch) { NeverRuns(ch); });
    }

    // Why each check kept was, where asked for (`explain`): for a report on
    // every function (Claims).
    bool explain = false;
    unordered_map<Node *, string> whys;

    template<typename Explain> void KeptWhere(Node *n, Explain why) {
        if (explain) whys[n] = why();
        if (checkfree.spans.empty()) return;
        vector<FnSpec *> in { judging };
        for (auto ib : inlined) in.push_back(ib->spec);
        RefuseKept(checkfree, n->line, in, "keeps a bounds check", why);
    }

    // The error for a check left at l, in the bodies `in` (ChainOf), where
    // the claim is about it. `what` is what that code does.
    template<typename Explain> void RefuseKept(const Claim &claim, Line l, const vector<FnSpec *> &in,
                                               const char *what, Explain explain) {
        auto own = InnermostSpan(claim.spans, l);
        vector<FnSpec *> path;
        if (!own) {
            path = ChainOf(claim, in);
            if (path.empty()) return;
        }
        auto why = explain();
        // One error per check, however many claiming functions reach it.
        for (auto &f : claimfails)
            if (f.line.fileidx == l.fileidx && f.line.line == l.line && f.why == why) return;
        string msg;
        if (own) {
            msg = cat(Claiming(own), " ", what, ": ", why);
        } else {
            // The calls from a claiming function to the check, then whose
            // text it is when that is another's: a block the body was passed,
            // or a check the optimizer placed at its caller's line.
            msg = Claiming(path[0]->sf);
            for (size_t i = 1; i < path.size(); i++)
                msg += cat(i == 1 ? " calls " : ", which calls ", path[i]->sf->qname);
            if (path.size() > 1) msg += ", which";
            msg += cat(" ", what);
            auto writer = WriterOf(l);
            if (!writer) msg += " in code written in a global initializer or a field's default";
            else if (writer->qname != path.back()->sf->qname)
                msg += cat(" in code written in fn ", writer->qname);
            msg += cat(": ", why);
        }
        claimfails.push_back({ l, why, msg });
    }

    // The reference obj is read through, and the variable that it would always
    // have to be for obj to be the array a (SettleNamedRefs).
    static pair<VarDef *, VarDef *> MissedName(Node *obj, VarDef *a) {
        for (; auto d = Is<Dot>(obj); obj = d->obj) {
            if (!a->componentowner || a->componentfield != d->fieldidx) return {};
            a = a->componentowner;
        }
        auto id = Is<Ident>(obj);
        auto t = id && id->vdef ? id->vdef->type : nullptr;
        if (!t || t->kind != TY_REF || !a->type || t->ref->sub->kind != a->type->kind) return {};
        if (a->type->kind == TY_STRUCT && t->ref->sub->struc->inst != a->type->struc->inst)
            return {};
        return { id->vdef, a };
    }

    // Index (or converted value) x against the length lent of obj, or for a
    // conversion (obj null) of the array index type `into` names, which a
    // check with this slack compared it with.
    string KeptWhy(Node *x, Node *obj, const Term &xt, const Term &lent, int64_t slack,
                   TypeExpr *into = nullptr) {
        auto xs = ExprText(x);
        auto against = obj ? cat(ExprText(obj), ".len") : cat(into->ix->arr->name, ".len");
        if (!lent.ok)
            return cat("the length of ", obj ? ExprText(obj) : string(into->ix->arr->name),
                       " is not one the analysis tracks here");
        auto t = x->exprtype;
        // Its type's range is all a loaded plain integer is known by.
        if ((Is<Index>(x) || Is<Dot>(x) || Is<Call>(x)) && !IsIndexT(t))
            return cat(xs, " is read out of an element, a field or a call result, whose "
                       "value the analysis does not know; an index type (`u32 in a`) for "
                       "what is stored there carries it (§3.11)");
        if (IsIndexOpt(t))
            return cat(xs, " may be null: a test of it in a local (`if m`) gives an index "
                       "without a check (§3.11)");
        if (!xt.ok) {
            if (Is<Ident>(x) && t && t->kind == TY_INT && t->intstorage == IS_U64)
                return cat(xs, " is a u64 variable, which the analysis does not track; an i64 "
                           "or an index type is");
            return cat("the analysis cannot relate ", xs, " to ", against);
        }
        if (!Query(Zero(), xt.b, xt.off)) return cat("nothing shows ", xs, " >= 0");
        auto rel = slack < 0 ? " < " : " <= ";
        if (IsIndexT(t) && obj) {
            auto [ref, is] = MissedName(obj, t->ix->arr);
            return cat("nothing shows ", xs, rel, against, "; ", xs, " is a ", TypeName(t),
                       ref ? cat(", and `", ref->name, "` may be another than `", is->name, "`")
                           : string(),
                       ", so `assert(", ExprText(obj), ".len >= ", t->ix->arr->name,
                       ".len)` where neither changes after it would settle it");
        }
        return cat("nothing shows ", xs, rel, against);
    }

    // The errors, each where the check is, with its source line.
    // What stays in functions that claim otherwise, as one error reporting them
    // all: each at its line, which the text echoes.
    CompileError ClaimError() {
        CompileError e;
        std::stable_sort(claimfails.begin(), claimfails.end(), [](const KeptCheck &a, const KeptCheck &b) {
            return pair { a.line.fileidx, a.line.line } < pair { b.line.fileidx, b.line.line };
        });
        for (auto &f : claimfails) {
            Diagnostic d;
            d.where = f.node ? LocOf(f.node) : LocOf(f.line);
            d.message = f.msg;
            d.related = std::move(f.related);
            d.text = ast.DiagnosticText(d);
            if (!e.msg.empty()) e.msg += "\n";
            e.msg += d.text;
            e.diags.push_back(std::move(d));
        }
        return e;
    }

    static string TypeName(TypeExpr *t) {
        string s;
        t->Dump(s);
        return s;
    }

    // What a completed check proves, for everything after it in evaluation
    // order: the generator runs each check when it is due, before any
    // statement of a later operand (CodeGen::Check, implementation.md
    // §3.15). Execution only continues past one with
    // 0 <= x <= len + slack (-1 for an index, 0 for a slice bound), so these
    // hold afterwards. A term's value is the machine's here even where the
    // addition forming it could have wrapped: a wrapped i64 value lies
    // outside [0, 2^48], which the check would have rejected.
    void CheckedFacts(const Term &x, const Term &lent, int64_t slack) {
        if (!x.ok) return;
        AddFactB(Zero(), x.b, x.off);
        if (lent.ok) AddFactB(x.b, lent.b, SatAdd(SatSub(lent.off, x.off), slack));
        QuotBack(x);
    }

    // One bound of a slice expression, as a term in the state at the moment
    // that bound is evaluated: absent means 0 (lower) or the length snapshot
    // (upper), and a from-end bound is that snapshot minus the term.
    Term SliceBound(Node *bn, bool fromend, const Term &lent, Term dflt) {
        if (!bn) return dflt;
        auto t = TermOf(bn);
        if (!t.ok) return {};
        if (!fromend) return t;
        if (t.b.kind != BK_ZERO || !lent.ok) return {};
        return Term { true, lent.b, SatSub(lent.off, t.off) };
    }

    // A completed `p[lo..hi]` has length exactly hi - lo: the check aborts
    // unless 0 <= lo <= hi <= len, so on any path that continues the
    // difference is the new length, and a slice's length never moves
    // afterwards (growing p leaves the slice's own header alone). The domain
    // can name that difference when both bounds sit on one base -- the
    // `src[lo..lo + W]` row idiom, a constant length -- or when the lower
    // bound is a constant, leaving a length offset from the upper bound's.
    Term SliceLenTerm(const Term &lot, const Term &hit) {
        if (!lot.ok || !hit.ok) return {};
        auto d = SatSub(hit.off, lot.off);
        if (!SmallOff(d)) return {};
        // A constant difference below zero is a slice that always aborts;
        // stating it as a length would only contradict `0 <= len`.
        if (lot.b == hit.b) return d < 0 ? Term {} : Term { true, Zero(), d };
        if (lot.b.kind == BK_ZERO) return Term { true, hit.b, d };
        if (mode == M_KILLS || !CmpAdmissible(lot) || !CmpAdmissible(hit)) return {};
        auto m = TmpBase();
        int64_t minlen = 0;
        if (auto dlh = Dist(lot.b, hit.b); dlh != INF) {
            auto lb = SatSub(d, dlh);
            if (lb > 0 && lb < CCAP) minlen = lb;
        }
        AddFactB(Zero(), m, SatSub(0, minlen));
        if (auto dhl = Dist(hit.b, lot.b); dhl != INF) {
            auto ub = SatAdd(dhl, d);
            if (ub >= 0 && ub < CCAP) AddFactB(m, Zero(), ub);
        }
        int64_t minlo = 0;
        if (auto d0l = Dist(Zero(), lot.b); d0l != INF) {
            auto lo = SatSub(lot.off, d0l);
            if (lo > 0 && lo < OFFCAP) minlo = lo;
        }
        AddFactB(m, hit.b, SatSub(hit.off, minlo));
        return Term { true, m, 0 };
    }

    // The length of the value the last walked SliceExpr produced, consumed by
    // the declaration or assignment that binds it.
    Term slicelen;

    bool SliceWithin(const Term &lent, const Term &lot, const Term &hit) {
        return lent.ok && lot.ok && hit.ok &&
               Query(Zero(), lot.b, lot.off) &&
               Query(lot.b, hit.b, SatSub(hit.off, lot.off)) &&
               Query(hit.b, lent.b, SatSub(lent.off, hit.off));
    }

    void JudgeSlice(SliceExpr *se, const Term &lent, const Term &lot, const Term &hit) {
        if (probing) {
            probefail = true;
            return;
        }
        sltotal++;
        auto ok = se->nobc || SliceWithin(lent, lot, hit);
        if (ok) { se->nobc = true; slelided++; }
        RecordLine(se->line, ok);
        if (!ok) KeptWhere(se, [&] {
            string why;
            if (!lent.ok)
                why = cat("the length of ", ExprText(se->obj),
                          " is not one the analysis tracks here");
            else if (!lot.ok || !hit.ok)
                why = "the analysis cannot relate the slice's bounds to the length";
            else if (!Query(Zero(), lot.b, lot.off))
                why = "nothing shows the lower bound >= 0";
            else if (!Query(lot.b, hit.b, SatSub(hit.off, lot.off)))
                why = "nothing shows the lower bound <= the upper bound";
            else
                why = cat("nothing shows the upper bound <= ", ExprText(se->obj), ".len");
            return cat("slice ", ExprText(se), ": ", why);
        });
    }

    // ------------------------------------------------------------------
    // Condition facts. Only added when evaluating the condition could not
    // have changed tracked state (the caller checks HasKillEffects), since
    // the comparisons ran against pre-kill values otherwise.

    // The comparison b makes where its outcome is `truth`, as an operator
    // between the terms of its operands; false where it is none, or compares
    // values the terms may not equal.
    bool CmpTerms(Binary *b, bool truth, TType &op, Term &lt, Term &rt) {
        op = b->op;
        if (op != T_LT && op != T_GT && op != T_LTEQ && op != T_GTEQ && op != T_EQ &&
            op != T_NEQ)
            return false;
        auto ltype = b->left->exprtype, rtype = b->right->exprtype;
        auto u64cmp = ltype && rtype && ltype->kind == TY_INT && rtype->kind == TY_INT &&
                      ltype->intstorage == IS_U64 && rtype->intstorage == IS_U64;
        if (!u64cmp && (!MachineInt(ltype) || !MachineInt(rtype))) return false;
        readingcond = true;
        lt = TermOf(b->left);
        rt = TermOf(b->right);
        readingcond = false;
        if (!lt.ok || !rt.ok || !CmpAdmissible(lt) || !CmpAdmissible(rt)) return false;
        if (u64cmp && (!NoWrap(lt, IS_U64) || !NoWrap(rt, IS_U64) ||
                       !Query(Zero(), lt.b, lt.off) || !Query(Zero(), rt.b, rt.off)))
            return false;
        if (!truth) op = Negated(op);
        return true;
    }

    static TType Negated(TType op) {
        switch (op) {
            case T_LT:   return T_GTEQ;
            case T_LTEQ: return T_GT;
            case T_GT:   return T_LTEQ;
            case T_GTEQ: return T_LT;
            case T_EQ:   return T_NEQ;
            case T_NEQ:  return T_EQ;
            default:     return op;
        }
    }

    // Deriving a term can state facts that hold only where it ran.
    bool ProbeCondition(Node *c, bool truth) {
        TemporaryFacts probe(*this);
        return CondProven(c, truth);
    }

    // Whether the condition c, which changes nothing tracked, comes out as
    // `truth` in this state.
    bool CondProven(Node *c, bool truth) {
        if (auto bl = Is<BoolLit>(c)) return bl->val == truth;
        if (auto u = Is<Unary>(c); u && u->op == T_NOT) return CondProven(u->child, !truth);
        auto b = Is<Binary>(c);
        if (!b) return false;
        if (b->op == T_ANDAND || b->op == T_OROR) {
            auto both = (b->op == T_ANDAND) == truth;
            auto l = CondProven(b->left, truth);
            if (both) return l && CondProven(b->right, truth);
            if (l) return true;
            // The left may have short-circuited. Facts derived while proving
            // the right (a completed remainder, a narrowed index) hold only
            // on the path that evaluated it.
            TemporaryFacts right(*this);
            return CondProven(b->right, truth);
        }
        TType op;
        Term lt, rt;
        if (!CmpTerms(b, truth, op, lt, rt)) {
            auto only = false;
            auto n = NonZeroBy(b, truth, only);
            return n && only && NonZero(n);
        }
        auto le = [&](const Term &x, const Term &y, int64_t d) {   // x <= y + d.
            // Weakening a bound at -CCAP is sound when stating it, but
            // not when asking for it. CmpTerms leaves room for the difference.
            return Query(x.b, y.b, y.off - x.off + d);
        };
        switch (op) {
            case T_LT:   return le(lt, rt, -1);
            case T_LTEQ: return le(lt, rt, 0);
            case T_GT:   return le(rt, lt, -1);
            case T_GTEQ: return le(rt, lt, 0);
            case T_EQ:   return le(lt, rt, 0) && le(rt, lt, 0);
            default:     return Unequal(lt, rt);
        }
    }

    // Whether the values of two terms usable in a comparison (CmpAdmissible)
    // are never the same.
    bool Unequal(const Term &x, const Term &y) {
        if (flow.Excludes(x.b, y.b, y.off - x.off) || Query(x.b, y.b, y.off - x.off - 1) ||
            Query(y.b, x.b, x.off - y.off - 1)) return true;
        if (flow.excluded.empty()) return false;
        // An inlined argument may name a copy. Try equality against
        // the whole graph, including the edges that define copies.
        TemporaryFacts equal(*this);
        StateLe(x, y, 0);
        StateLe(y, x, 0);
        return Infeasible();
    }

    // The first conjunct of the condition c that is not proven.
    string Unproven(Node *c) {
        TemporaryFacts holds(*this);
        while (true) {
            auto b = Is<Binary>(c);
            if (!b || b->op != T_ANDAND) return SourceText(c);
            if (CondProven(b->left, true)) { CondFacts(b->left, true); c = b->right; }
            else c = b->left;
        }
    }

    void CondFacts(Node *c, bool truth) {
        if (mode == M_KILLS) return;
        // A condition can name the same let on many paths, and a chain
        // of lets can be much deeper than any one expression.
        struct Test { Node *node; bool truth; };
        small_vector<Test, 4> todo = { { c, truth } };
        optional<map<const VarDef *, bool>> expanded;
        while (!todo.empty()) {
            auto [n, yes] = todo.back();
            todo.pop_back();
            if (auto u = Is<Unary>(n); u && u->op == T_NOT) {
                todo.push_back({ u->child, !yes });
                continue;
            }
            if (auto b = Is<Binary>(n)) {
                if ((b->op == T_ANDAND && yes) || (b->op == T_OROR && !yes)) {
                    todo.push_back({ b->right, yes });
                    todo.push_back({ b->left, yes });
                } else if (mode == M_REFUTE && (b->op == T_ANDAND || b->op == T_OROR)) {
                    // A false conjunction or a true disjunction gives no
                    // individual facts, but both operands may rule it out.
                    if (ProbeCondition(b, !yes)) Never();
                } else StateComparison(b, yes);
                continue;
            }
            if (mode != M_REFUTE) continue;
            if (auto bl = Is<BoolLit>(n); bl && bl->val != yes) Never();
            auto id = Is<Ident>(n);
            if (!id) continue;
            auto it = fixedconds.find(id->vdef);
            if (it == fixedconds.end()) continue;
            if (!expanded) expanded.emplace();
            auto [seen, first] = expanded->emplace(id->vdef, yes);
            if (first) todo.push_back({ it->second, yes });
            else if (seen->second != yes) Never();
        }
    }

    void StateComparison(Binary *b, bool truth) {
        TType op;
        Term lt, rt;
        if (!CmpTerms(b, truth, op, lt, rt)) {
            auto only = false;
            auto id = Is<Ident>(NonZeroBy(b, truth, only));
            // Of what a clause read at a call says, only terms are kept.
            if (!id || passed || !FullU64(id->vdef)) return;
            auto zero = Term { true, Zero(), 0 };
            StateOutside(Term { true, VarBase(id->vdef), 0 }, zero, zero);
            return;
        }
        switch (op) {
            case T_LT:   StateLe(lt, rt, -1); break;
            case T_LTEQ: StateLe(lt, rt, 0); break;
            case T_GT:   StateLe(rt, lt, -1); break;
            case T_GTEQ: StateLe(rt, lt, 0); break;
            case T_EQ:   StateLe(lt, rt, 0); StateLe(rt, lt, 0); break;
            default:     StateOutside(lt, rt, rt); break;
        }
    }

    // x <= y + d.
    void StateLe(const Term &x, const Term &y, int64_t d) {
        auto c = SatAdd(SatSub(y.off, x.off), d);
        if (mode == M_REFUTE && x.b == y.b && c < 0) Never();   // Of two constants.
        AddFactB(x.b, y.b, c);
    }

    // An excluded point survives even without an order. Either order of
    // learning x != y and x <= y gives x < y (see AddFactB).
    void StateOutside(const Term &x, const Term &lo, const Term &hi) {
        // Match ranges can have endpoints outside the comparison domain.
        if (lo.off <= -CCAP || hi.off >= CCAP || x.off <= -CCAP || x.off >= CCAP) return;
        if (Query(lo.b, x.b, x.off - lo.off)) StateLe(hi, x, -1);
        else if (Query(x.b, hi.b, hi.off - x.off)) StateLe(x, lo, -1);
        if (!(lo.b == hi.b) || lo.off != hi.off || x.b == lo.b) return;
        auto c = lo.off - x.off;
        if (c <= -CCAP || c >= CCAP || flow.Excludes(x.b, lo.b, c)) return;
        if (flow.excluded.size() >= MAXFACTS) flow.excluded.erase(flow.excluded.begin());
        flow.excluded.push_back({ x.b, lo.b, c });
    }

    // ------------------------------------------------------------------
    // Speculation probes (Binary::specidx).

    bool probing = false;       // Walking a right operand for ProbeRight.
    bool probefail = false;     // A bounds check in it did not hold.

    // A right operand worth probing: operators, variables, fields, elements,
    // casts and constants only, with an index among them. Walking these
    // changes nothing but the flow and the memo of derived terms.
    static bool ProbeShape(Node *n, bool &index) {
        if (Is<Index>(n)) index = true;
        else if (!Is<Binary>(n) && !Is<Unary>(n) && !Is<Ident>(n) && !Is<Dot>(n) &&
                 !Is<AsCast>(n) && !Is<IntLit>(n) && !Is<FltLit>(n) && !Is<BoolLit>(n) &&
                 !Is<NullLit>(n))
            return false;
        auto ok = true;
        n->Children([&](Node *ch) { ok = ok && ProbeShape(ch, index); });
        return ok;
    }

    // Whether every bounds check in the right operand of && or || holds in
    // the state after the left operand, without the facts the left
    // establishes or those of a && or || nested in the right operand, whose
    // own right operands codegen may evaluate unconditionally too. The walk
    // judges nothing for the program and leaves the state as it was.
    void ProbeRight(Binary *bn) {
        auto index = false;
        if (!ProbeShape(bn->right, index) || !index) return;
        auto savedflow = flow;
        auto savedderived = derived;
        auto savedslicelen = slicelen;
        probing = true;
        probefail = false;
        Walk(bn->right);
        probing = false;
        flow = std::move(savedflow);
        derived = std::move(savedderived);
        slicelen = savedslicelen;
        bn->specidx = probefail || bn->specidx < 0 ? -1 : 1;
    }

    // ------------------------------------------------------------------
    // Prescans.

    void NoteVar(VarDef *v) {
        if (v && v->type && v->type->kind == TY_INT && v->type->intstorage != IS_VARINT)
            intvars.insert(v);
    }

    void MarkAddr(Node *n) {
        for (auto cur = n;;) {
            if (auto id = Is<Ident>(cur)) {
                auto v = id->vdef;
                if (!v) return;
                addrof.insert(v);
                if (v->isglobal) gaddr.insert(v);
                auto [k, u] = UltOf(v);
                if (k == UK_OWNED && u && u != v) {
                    addrof.insert(u);
                    if (u->isglobal) gaddr.insert(u);
                }
                return;
            }
            if (auto d = Is<Dot>(cur)) { cur = d->obj; continue; }
            if (auto ix = Is<Index>(cur)) { cur = ix->obj; continue; }
            if (auto u2 = Is<Unary>(cur)) { cur = u2->child; continue; }
            return;
        }
    }

    // Names the place ahead of the walks, so a kill summary can report it.
    void NotePlace(Node *n) { PlaceOf(n); }

    // Which variable an index/bound expression pivots on, for relating it to
    // the array it indexes when selecting `v <= len(P)` invariant candidates.
    static VarDef *PivotVar(Node *n) {
        if (auto id = Is<Ident>(n)) return id->vdef;
        if (auto b = Is<Binary>(n); b && (b->op == T_PLUS || b->op == T_MINUS)) {
            if (auto v = PivotVar(b->left)) return v;
            return PivotVar(b->right);
        }
        return nullptr;
    }

    void NoteRel(Node *obj, Node *idx) {
        if (!idx) return;
        auto v = PivotVar(idx);
        if (!v) return;
        auto pid = PlaceOf(obj);
        if (pid >= 0) relpids[v].insert(pid);
    }

    // ------------------------------------------------------------------
    // The two walks. Both dispatch to the per-node overrides at the end of
    // this file; a null child is simply nothing to analyze.

    // Analyzes `n` in its program position; false when control provably does
    // not continue past it. Value positions discard the return value, but in
    // M_REFUTE later operands cannot run after one that diverges.
    bool Walk(Node *n) {
        if (!n) return true;
        if (mode == M_REFUTE) {
            auto fell = n->BceWalk(*this);
            if (fell && yields.count(n)) {
                vector<Yielded> results;
                for (size_t i = 0; i < judging->results.size(); i++)
                    results.push_back(YieldedTerm(i, n));
                JudgeReturn(n, results);
            }
            if (!fell && doubt && weighing && !mayhaveleft && !Infeasible()) mayhaveleft = true;
            if (!fell) flow.dead = true;
            return fell;
        }
        if (lanerecs.empty() || mode != M_JUDGE || probing) return n->BceWalk(*this);
        auto pre = LaneBefore(n);
        auto fell = n->BceWalk(*this);
        NoteLane(n, pre);
        return fell;
    }

    void Mark(Node *n) { if (n) n->BceMark(*this); }

    // The parts of an assignment target that are themselves evaluated: the
    // location is written rather than read, but an index into it is computed
    // and bounds-checked like any other.
    void WalkLvalParts(Node *n) {
        if (Is<Ident>(n)) return;
        if (auto d = Is<Dot>(n)) { Walk(d->obj); return; }
        if (auto ix = Is<Index>(n)) { Walk(ix); return; }
        Walk(n);
    }

    // Jumps that would bind a loop/block whose body is `n` (stops at nested
    // loops; inlined bodies are transparent, over-approximating is fine):
    // breaks, and with `iteration` the continues that cut an iteration short
    // as well. A `block { }` binds the breaks inside it but not the
    // continues, which still go to the loop around it.
    bool HasJumps(Node *n, bool breaks, bool continues) {
        if (!n) return false;
        if ((breaks && Is<Break>(n)) || (continues && Is<Continue>(n))) return true;
        // A for loop binds jumps only in its body. Its input runs in the
        // enclosing scope, before the new loop starts.
        if (auto fl = Is<ForLoop>(n)) return HasJumps(fl->iter, breaks, continues);
        if (Is<While>(n) || Is<LoopExpr>(n)) return false;
        if (Is<EarlyBlock>(n)) breaks = false;
        if (!breaks && !continues) return false;
        auto found = false;
        RunChildren(n, [&](Node *ch) { found = found || HasJumps(ch, breaks, continues); });
        return found;
    }

    bool HasBreaks(Node *n) { return HasJumps(n, true, false); }

    // A break or continue makes a loop body's per-iteration push count
    // unreliable; a return does not (it leaves the loop for good, and the
    // facts are stated after it).
    bool HasIterationJumps(Node *n) { return HasJumps(n, true, true); }

    // A leading exit test can end a loop before any of the writes that
    // would make its next iteration different. Test it with the entry
    // facts, as for the condition of a while.
    // The break or return it leaves by, null where it may not leave.
    Node *ExitsOnEntry(Block *body) {
        if (mode != M_REFUTE) return nullptr;
        auto first = [](Block *p) { return p->stmts.empty() ? p->tail : p->stmts.front(); };
        auto guard = Is<IfExpr>(first(body));
        if (!guard) return nullptr;
        auto jump = first(guard->thenb);
        // A return's operand may break instead, and the value of a break
        // may change what would otherwise still hold at the loop exit.
        auto br = Is<Break>(jump);
        if ((!br && !Is<Return>(jump)) || HasJumps(jump, !br, true) ||
            (br && br->val && HasKillEffects(br->val)) ||
            HasIterationJumps(guard->cond) || HasKillEffects(guard->cond)) return nullptr;
        return ProbeCondition(guard->cond, true) ? jump : nullptr;
    }

    // Collects the place ids `n` can invalidate into `out`.
    void SummarizeInto(Node *n, set<int> &out) {
        KillsScope ks(*this, &out);
        Walk(n);
    }

    // Reference variables `n` indexes, whose pointee is an array with a
    // length worth reading once (a fixed array's is a constant).
    void RefIndexed(Node *n, vector<VarDef *> &out) {
        if (!n) return;
        if (auto ix = Is<Index>(n))
            if (auto id = Is<Ident>(ix->obj); id && id->vdef && id->vdef->type) {
                auto t = id->vdef->type;
                auto s = t->kind == TY_REF ? t->ref->sub : nullptr;
                if (s && s->kind == TY_ARRAY && s->arr->akind != A_FIXED &&
                    std::find(out.begin(), out.end(), id->vdef) == out.end())
                    out.push_back(id->vdef);
            }
        RunChildren(n, [&](Node *ch) { RefIndexed(ch, out); });
    }

    // The references to structs `n` binds to just another variable, which
    // they stand for while they live: `let r = v`, `let r = &v`, as an
    // inlined callee's reference parameter is bound to its argument.
    static void BoundRefs(Node *n, unordered_map<VarDef *, VarDef *> &out) {
        if (!n) return;
        if (auto vd = Is<VarDecl>(n); vd && vd->defs.size() == 1 && vd->inits.size() == 1) {
            auto d = vd->defs[0];
            auto init = vd->inits[0];
            if (auto u = Is<Unary>(init); u && u->op == T_BITAND) init = u->child;
            auto id = Is<Ident>(init);
            auto pointee = [](TypeExpr *t) { return t && t->kind == TY_REF ? t->ref->sub : t; };
            auto a = d && d->type && d->type->kind == TY_REF ? d->type->ref->sub : nullptr;
            auto b = id && id->vdef ? pointee(id->vdef->type) : nullptr;
            if (a && b && !d->isvar && !d->type->ref->optional && id->vdef != d &&
                a->kind == TY_STRUCT && b->kind == TY_STRUCT && a->struc->st == b->struc->st &&
                a->struc->inst == b->struc->inst)
                out[d] = id->vdef;
        }
        RunChildren(n, [&](Node *ch) { BoundRefs(ch, out); });
    }

    // The grow-only and grow-shrink arrays `n` indexes that are fields of a
    // struct a variable holds or references, reached by fields alone (no
    // stored reference read on the way): the variable and the field indices.
    // A root `bound` maps to another variable is named by that one, so that a
    // reference bound afresh at every iteration, such as an inlined callee's
    // parameter, names the storage it stands for.
    void FieldIndexed(Node *n, const unordered_map<VarDef *, VarDef *> &bound,
                      vector<FieldPath> &out) {
        if (!n) return;
        auto ix = Is<Index>(n);
        auto d = ix ? Is<Dot>(ix->obj) : nullptr;
        auto ft = d && d->fieldidx >= 0 ? FieldTypeOf(d) : nullptr;
        if (ft && ft->kind == TY_ARRAY &&
            (ft->arr->akind == A_GROW || ft->arr->akind == A_GROWSHRINK)) {
            vector<int> path;
            Node *cur = d;
            auto ok = true;
            while (auto dd = Is<Dot>(cur)) {
                auto ot = dd->obj->exprtype;
                if (dd->fieldidx < 0 || ReadsStoredRef(dd) || !ot) { ok = false; break; }
                path.push_back(dd->fieldidx);
                cur = dd->obj;
                // Only the root may be a reference.
                if (ot->kind == TY_REF ? !Is<Ident>(cur) : ot->kind != TY_STRUCT) ok = false;
                if (!ok || ot->kind == TY_REF) break;
            }
            auto id = Is<Ident>(cur);
            if (ok && id && id->vdef) {
                auto root = id->vdef;
                for (auto guard = 0; guard < 16; guard++) {
                    auto it = bound.find(root);
                    if (it == bound.end()) break;
                    root = it->second;
                }
                std::reverse(path.begin(), path.end());
                FieldPath fp { root, path };
                if (std::find(out.begin(), out.end(), fp) == out.end()) out.push_back(fp);
            }
        }
        RunChildren(n, [&](Node *ch) { FieldIndexed(ch, bound, out); });
    }

    // Which of the reference variables a loop indexes keep the same array,
    // base and length throughout: an array behind a reference has both halves
    // of its view in memory the C backend must reload after every byte store
    // (§6.5 also makes growth during iteration legal), and only a grow, a
    // shrink, a whole-value write or a call that can reach the array changes
    // them -- exactly what the kill summary reports. Codegen reads the view of
    // each variable named here once, before the loop. The same holds for the
    // arrays it indexes in fields (`fout`), whose header sits in the struct.
    struct LoopViews {
        vector<pair<VarDef *, int>> named;
        vector<pair<FieldPath, int>> fnamed;
        bool Empty() const { return named.empty() && fnamed.empty(); }
    };

    LoopViews PrepLoopViews(Node *body, Node *cond) {
        LoopViews lv;
        if (mode != M_JUDGE) return lv;
        // A view read ahead of the loop is a C local, which a yield in the
        // loop does not keep.
        if (HasYield(body) || HasYield(cond)) return lv;
        vector<VarDef *> vars;
        RefIndexed(body, vars);
        RefIndexed(cond, vars);
        unordered_map<VarDef *, VarDef *> bound;
        BoundRefs(body, bound);
        BoundRefs(cond, bound);
        vector<FieldPath> fields;
        FieldIndexed(body, bound, fields);
        FieldIndexed(cond, bound, fields);
        // The summary only reports kills for places that already exist, so
        // name them all before walking.
        for (auto v : vars) {
            auto pid = PlaceOfVar(v);
            if (pid >= 0) lv.named.push_back({ v, pid });
        }
        for (auto &fp : fields) {
            auto rt = fp.first->type;
            if (!rt) continue;
            vector<int> path;
            if (rt->kind == TY_REF) path.push_back(-1);
            path.insert(path.end(), fp.second.begin(), fp.second.end());
            // The declared type of the last field, which FieldIndexed checked.
            auto st = rt->kind == TY_REF ? rt->ref->sub : rt;
            TypeExpr *ft = nullptr;
            for (auto f : fp.second) {
                if (!st || st->kind != TY_STRUCT) { ft = nullptr; break; }
                auto inst = st->struc->inst;
                ft = inst ? inst->ftypes[f] : st->struc->st->fields[f].type;
                st = ft;
            }
            auto pid = ft ? PlaceFor(fp.first, path, ft) : -1;
            if (pid >= 0) lv.fnamed.push_back({ fp, pid });
        }
        return lv;
    }

    static void FinishLoopViews(const LoopViews &lv, const set<int> &kills,
                                vector<VarDef *> &out, vector<FieldPath> &fout) {
        out.clear();
        fout.clear();
        for (auto &[v, pid] : lv.named) if (!kills.count(pid)) out.push_back(v);
        for (auto &[fp, pid] : lv.fnamed) if (!kills.count(pid)) fout.push_back(fp);
    }

    // The variables declared anywhere inside `n`.
    static void DeclaredIn(Node *n, set<VarDef *> &out) {
        if (!n) return;
        if (auto vd = Is<VarDecl>(n)) for (auto d : vd->defs) if (d) out.insert(d);
        if (auto fl = Is<ForLoop>(n)) {
            if (fl->vdef) out.insert(fl->vdef);
            if (fl->idxdef) out.insert(fl->idxdef);
        }
        if (auto m = Is<MatchExpr>(n))
            for (auto &arm : m->arms) if (arm.binder) out.insert(arm.binder);
        if (auto c = Is<Call>(n)) for (auto p : c->fvparams) if (p) out.insert(p);
        RunChildren(n, [&](Node *ch) { DeclaredIn(ch, out); });
    }

    // Runs the walk over `n` recording only kill effects into a scratch flow;
    // returns whether anything tracked was changed. A variable `n` declares
    // itself does not count: the comparisons a condition contributes facts
    // from cannot name it (it is out of their scope) except through a block
    // operand that declares it, whose value is read after the declaration.
    bool HasKillEffects(Node *n) {
        set<VarDef *> fresh;
        DeclaredIn(n, fresh);
        KillsScope ks(*this);
        auto savedfresh = freshvars;
        freshvars = &fresh;
        Walk(n);
        freshvars = savedfresh;
        return anybump;
    }

    // Applies the kill effects of `n` to the current flow (loop-entry havoc),
    // optionally recording invalidated place ids into `out`.
    void StripKills(Node *n, set<int> *out = nullptr) {
        auto saved = mode;
        auto savedk = ksum;
        if (out) ksum = out;
        mode = M_KILLS;
        Walk(n);
        mode = saved;
        ksum = savedk;
    }

    // A value a join names by one base, p, that each incoming flow knows by
    // a term of its own: ta in the first, tb in the second.
    struct Phi { Base p; Term ta, tb; };

    // Keeps what both flows show a value never to be, where one of them does
    // so by an order or has given the variable another value: after
    // `if d == 0 { d = 1; }`, d is not 0.
    void MeetExclusions(Flow &r, const Flow &a, const Flow &b, span<const Phi> vals) {
        auto never = [](const Flow &f, const Term &t, int64_t c) {
            if (t.b.kind == BK_ZERO) return t.off != c;
            c = SatSub(c, t.off);
            if (f.Excludes(t.b, Zero(), c)) return true;
            for (auto &h : f.facts)
                if ((h.l == t.b && h.r == Zero() && h.c < c) ||
                    (h.l == Zero() && h.r == t.b && SatSub(0, h.c) > c)) return true;
            return false;
        };
        auto keep = [&](const Base &p, const Term &ta, const Term &tb, int64_t c) {
            if (c <= -CCAP || c >= CCAP || r.excluded.size() >= MAXFACTS ||
                r.Excludes(p, Zero(), c) || !never(a, ta, c) || !never(b, tb, c)) return;
            r.excluded.push_back({ p, Zero(), c });
        };
        for (auto f : { &a, &b })
            for (auto &e : f->excluded) {
                auto left = e.r == Zero();
                if (!left && !(e.l == Zero())) continue;
                auto x = left ? e.l : e.r;
                auto c = left ? e.c : -e.c;
                if (x.kind == BK_VAR && x.gen == f->vgen.Get(x.id)) {
                    auto at = [&](const Flow &g) { return Base { BK_VAR, x.id, g.vgen.Get(x.id) }; };
                    keep(at(r), { true, at(a), 0 }, { true, at(b), 0 }, c);
                }
                for (auto &v : vals) {
                    auto &t = f == &a ? v.ta : v.tb;
                    if (t.b == x) keep(v.p, v.ta, v.tb, SatAdd(c, t.off));
                }
            }
    }

    // The join keeps the facts both flows state. A variable one of them
    // re-bound is named after the join by the later generation, which the
    // other flow never mentions, and an if's value by a base neither does
    // (vals): for those, the facts the meet compares are what each flow
    // implies, its shortest paths against every base either flow names,
    // with the value defined as the flow's own term. A re-bound variable
    // whose base a flow states nothing about is left out: what that flow
    // knows of it is only its axioms, which hold of the joined value anyway.
    Flow Meet(const Flow &a, const Flow &b, span<const Phi> vals = {}) {
        if (a.dead != b.dead) {     // Only the other one gets here.
            auto r = a.dead ? b : a;
            for (auto &v : vals) {
                auto &t = a.dead ? v.tb : v.ta;
                if (t.b == v.p) continue;
                r.facts.push_back({ v.p, t.b, t.off });
                r.facts.push_back({ t.b, v.p, SatSub(0, t.off) });
                r.ver = ++flowseq;
            }
            return r;
        }
        Flow r;
        r.dead = a.dead;
        for (auto &e : a.excluded)
            if (b.Excludes(e.l, e.r, e.c)) r.excluded.push_back(e);
        r.ver = ++flowseq;
        for (auto &f : a.facts)
            for (auto &g : b.facts)
                if (f.l == g.l && f.r == g.r) {
                    r.facts.push_back({ f.l, f.r, std::max(f.c, g.c) });
                    break;
                }
        for (auto &l : a.lins)
            for (auto &k : b.lins)
                if (l.tmp == k.tmp && l.x.b == k.x.b && l.x.off == k.x.off) {
                    r.lins.push_back(l);
                    r.lins.back().exact = l.exact && k.exact;
                    break;
                }
        r.vgen = Gens::Max(a.vgen, b.vgen);
        r.pgen = Gens::Max(a.pgen, b.pgen);
        std::set_intersection(a.lestated.begin(), a.lestated.end(), b.lestated.begin(),
                              b.lestated.end(), std::back_inserter(r.lestated));
        if (mode == M_KILLS) return r;
        MeetExclusions(r, a, b, vals);
        auto named = [](const Flow &f, const Base &x) {
            if (x.kind == BK_ZERO) return true;
            for (auto &g : f.facts) if (g.l == x || g.r == x) return true;
            return false;
        };
        small_vector<Phi, 4> phis;
        for (auto &v : vals) phis.push_back(v);
        for (auto &g : r.vgen.gens) {
            auto ga = Base { BK_VAR, g.id, a.vgen.Get(g.id) };
            auto gb = Base { BK_VAR, g.id, b.vgen.Get(g.id) };
            if (ga.gen != gb.gen && IntBaseVar(varof[g.id]) && named(a, ga) && named(b, gb))
                phis.push_back({ Base { BK_VAR, g.id, g.gen }, { true, ga, 0 }, { true, gb, 0 } });
        }
        // Join lengths in the source walk, where both definite failures
        // and promises need the bounds common to the two branches.
        if (mode == M_REFUTE) for (auto &g : r.pgen.gens) {
            auto ga = Base { BK_LEN, g.id, a.pgen.Get(g.id) };
            auto gb = Base { BK_LEN, g.id, b.pgen.Get(g.id) };
            if (ga.gen != gb.gen && named(a, ga) && named(b, gb))
                phis.push_back({ Base { BK_LEN, g.id, g.gen }, { true, ga, 0 }, { true, gb, 0 } });
        }
        if (phis.empty()) return r;
        // The bases the joined flow still names: zero, lengths and variables
        // at their joined generations, and the phis. A temporary or an older
        // generation, left from an inlined call or a branch, would only give
        // facts nothing reads, which crowd out the guards the join sits under.
        auto current = [&](const Base &x) {
            switch (x.kind) {
                case BK_ZERO: return true;
                case BK_LEN: return x.gen == r.pgen.Get(x.id);
                case BK_VAR: return x.gen == r.vgen.Get(x.id);
                default: return false;
            }
        };
        small_vector<Base, 32> to = { Zero() };
        auto add = [&](const Base &x) {
            for (auto &y : to) if (y == x) return;
            to.push_back(x);
        };
        for (auto &f : a.facts) { if (current(f.l)) add(f.l); if (current(f.r)) add(f.r); }
        for (auto &f : b.facts) { if (current(f.l)) add(f.l); if (current(f.r)) add(f.r); }
        for (auto &v : vals) { if (current(v.ta.b)) add(v.ta.b); if (current(v.tb.b)) add(v.tb.b); }
        for (auto &ph : phis) add(ph.p);
        // What one flow implies about each phi against each base, both ways
        // (INF where nothing), from a scratch copy of it in which the phis
        // are defined. Either flow may be the current one itself.
        auto implied = [&](const Flow &f, bool first) {
            auto scratch = f;
            std::swap(flow, scratch);
            for (auto &ph : phis) {
                auto &t = first ? ph.ta : ph.tb;
                if (t.b == ph.p && !t.off) continue;
                flow.facts.push_back({ ph.p, t.b, t.off });
                flow.facts.push_back({ t.b, ph.p, SatSub(0, t.off) });
            }
            Changed();
            // A variable this flow does not name may not exist on it: nothing
            // is said about it, nor by way of it.
            small_vector<Base, 32> here;
            small_vector<int, 32> at;
            for (size_t i = 0; i < to.size(); i++) {
                if (to[i].kind == BK_VAR && !Mentioned(to[i])) continue;
                here.push_back(to[i]);
                at.push_back((int)i);
            }
            vector<int64_t> out(phis.size() * to.size() * 2, INF);
            for (size_t k = 0; k < phis.size(); k++) {
                auto up = DistsFrom(phis[k].p, here), dn = DistsFrom(phis[k].p, here, true);
                for (size_t i = 0; i < here.size(); i++) {
                    auto j = (k * to.size() + at[i]) * 2;
                    out[j] = up[i];
                    out[j + 1] = dn[i];
                }
            }
            std::swap(flow, scratch);
            return out;
        };
        auto fa = implied(a, true), fb = implied(b, false);
        // A bound both flows imply, at the weaker constant. Bounds as far
        // out as the axioms' only crowd the table, and one the joined facts
        // already state is only tightened. The new ones go in front, where
        // AddFactB evicts first, so the facts both flows state outlast them.
        vector<Fact> extra;
        for (size_t k = 0, j = 0; k < phis.size(); k++)
            for (size_t i = 0; i < to.size(); i++, j += 2)
                for (size_t dir = 0; dir < 2; dir++) {
                    if (to[i] == phis[k].p) continue;
                    if (!SmallOff(fa[j + dir]) || !SmallOff(fb[j + dir])) continue;
                    auto c = std::max(fa[j + dir], fb[j + dir]);
                    auto l = dir ? to[i] : phis[k].p, rb = dir ? phis[k].p : to[i];
                    auto known = false;
                    for (auto &h : r.facts)
                        if (h.l == l && h.r == rb) {
                            h.c = std::min(h.c, c);
                            known = true;
                            break;
                        }
                    if (!known) extra.push_back({ l, rb, c });
                }
        auto room = MAXFACTS > r.facts.size() ? MAXFACTS - r.facts.size() : 0;
        if (extra.size() > room) extra.resize(room);
        r.facts.insert(r.facts.begin(), extra.begin(), extra.end());
        return r;
    }

    // ------------------------------------------------------------------
    // Per-specialization driver.

    // Everything the prescan and the walks collect for one body.
    void ResetSpecState() {
        // Place IDs and their generations belong to this body's prescan.
        // Interprocedural summaries use variables/parameter indices, never
        // these IDs. Keeping old places makes every kill scan earlier bodies.
        flow = Flow {};
        places.clear();
        placeids.clear();
        placed.clear();
        anysame = false;
        addrof.clear();
        intvars.clear();
        u64ok.clear();
        boundarr.clear();
        boundviews.clear();
        wdecl.clear();
        wbad.clear();
        wkinds.clear();
        relpids.clear();
        derived.clear();
        callresults.clear();
        effectfulterms.clear();
        cands.clear();
        ge0.clear();
        lelen.clear();
        rebound.clear();
        mono.clear();
        ownvars.clear();
        classparams.clear();
        ownclasses.clear();
    }

    void NoteOwn(VarDef *v) { if (v) ownvars.insert(v); }

    // Fresh per-body state plus the prescan: the parameters are the body's
    // own variables, grouped by root class for the effect summary.
    void SetupSpec(FnSpec *sp) {
        ResetSpecState();
        for (size_t j = 0; j < sp->params.size(); j++) {
            auto p = sp->params[j];
            ownvars.insert(p);
            if (p->type && IsRefOrSlice(p->type) && p->ref.Root())
                classparams[p->ref.Root()].push_back((int)j);
        }
        for (auto cr : sp->classroots) if (cr) ownclasses.insert(cr);
        IndexPlaces();
        Mark(sp->body);
        for (auto &p : sp->promises) Mark(p.cond);
    }

    void RunSpec(FnSpec *sp) {
        if (!sp->body) return;   // An extern fn (§7.10).
        judging = sp;
        if (unoptimized) {
            sized = IsSized(sp);
            weighing = sized || HasExpansions(sp->body);
            mayhaveleft = false;
        }
        SetupSpec(sp);
        for (auto v : wdecl)
            if (v && v->type && v->type->kind == TY_INT && v->type->intstorage == IS_U64 &&
                !IsIndexT(v->type) && !wbad.count(v) && !v->captured && !v->isglobal &&
                !v->isparam && !addrof.count(v))
                u64ok.insert(v);
        // Whole-body kill summary: which places and variables any path can
        // invalidate or re-bind.
        set<int> bumped, shrunk;
        set<VarDef *> vbumped;
        {
            KillsScope ks(*this, &bumped, &shrunk, &vbumped, &rebound);
            flow = Flow {};
            Walk(sp->body);
        }
        // Invariant candidates: eligible variables against this spec's
        // never-invalidated places.
        auto eligible = [&](VarDef *v) {
            return v && wdecl.count(v) && !wbad.count(v) && !v->captured && !v->isglobal &&
                   !v->isparam && !addrof.count(v) && IntBaseVar(v);
        };
        auto buildcands = [&] {
            cands.clear();
            for (auto v : wdecl) {
                if (!eligible(v)) continue;
                auto &c = cands[v];
                auto rit = relpids.find(v);
                if (rit != relpids.end())
                    for (auto pid : rit->second) {
                        // `v <= len(P)` survives any growth of P, so only a
                        // shrink (or a re-bound access path) rules P out. A
                        // rebind of P's root does not (LeLenHolds).
                        if (shrunk.count(pid) || vbumped.count(places[pid].rootv)) continue;
                        if (c.le.size() >= 8) break;
                        c.le.push_back({ pid, 0 });
                    }
            }
        };
        // What a promise bounds its results by may bound any variable they are
        // worked out in, whether that indexes the array or not.
        if (unoptimized) for (auto &p : sp->promises) {
            function<void(Node *)> lens = [&](Node *n) {
                auto d = Is<Dot>(n);
                auto pid = d && d->member == B_LEN ? PlaceOf(d->obj) : -1;
                if (pid >= 0) for (auto v : wdecl) relpids[v].insert(pid);
                RunChildren(n, lens);
            };
            lens(p.cond);
        }
        buildcands();
        while (!cands.empty()) {
            ge0.clear();
            for (auto &[v, ok] : gge0) if (ok) ge0.insert(v);
            for (auto v : u64ok) ge0.insert(v);
            mode = M_RECORD;
            flow = Flow {};
            SeedEntryFacts(sp);
            derived.clear();
            Walk(sp->body);
            auto dropped = false;
            for (auto it = u64ok.begin(); it != u64ok.end();) {
                auto cit = cands.find(*it);
                if (cit == cands.end() || !cit->second.declseen || !cit->second.ge0) {
                    it = u64ok.erase(it);
                    dropped = true;
                } else ++it;
            }
            if (!dropped) break;
            buildcands();
        }
        ge0.clear();
        for (auto &[v, ok] : gge0) if (ok) ge0.insert(v);
        for (auto &[v, c] : cands) {
            if (!c.declseen) continue;
            if (c.ge0) ge0.insert(v);
            if (!c.le.empty()) lelen[v] = c.le;
            // Shifts are monotone by their sign; a plain assignment
            // counts only where the recording walk proved its direction.
            auto &wk = wkinds[v];
            auto dec = !wk.inc && (!wk.setw || c.setdec);
            auto inc = !wk.dec && (!wk.setw || c.setinc);
            if (c.wrapfree && dec != inc) mono[v] = inc ? 1 : -1;
        }
        mode = unoptimized ? M_REFUTE : M_JUDGE;
        flow = Flow {};
        SeedEntryFacts(sp);
        derived.clear();
        auto promises = unoptimized && !sp->promises.empty();
        yields.clear();
        deferred.clear();
        if (promises && !sp->rets.empty()) NoteYields(sp->body);
        auto fell = Walk(sp->body);
        if (promises && fell && sp->rets.empty()) JudgeReturn(nullptr, {});
        mode = M_JUDGE;
    }

    // ------------------------------------------------------------------
    // Whole-program drivers: the call graph, the effect summaries.

    // Call sites in one tree, for the caller `from` (null for a global
    // initializer or field default): the graph edges, the site counts, and
    // the optimizer-style use count that checks them.
    void ScanCalls(Node *n, FnSpec *from, map<FnSpec *, int> &uses) {
        if (!n) return;
        if (!namedvars.empty()) BindRefs(n);
        if (auto c = Is<Call>(n)) {
            if (unoptimized) StartedBy(c, [&](FnSpec *sp) { callees[from].push_back(sp); });
            if (c->spec) {
                if (c->builtin < 0) {
                    nsites[c->spec]++;
                    uses[c->spec]++;
                    if (from || unoptimized) callees[from].push_back(c->spec);
                } else if (!unoptimized) {
                    opaquesites.insert(c->spec);   // A thread's entry point (thread_spawn).
                }
            }
            for (auto &fs : c->fmtspecs) {
                if (!unoptimized) opaquesites.insert(fs.second);
                uses[fs.second]++;
            }
            for (auto d : c->dispatch) {
                nsites[d]++;
                uses[d]++;
                if (from || unoptimized) callees[from].push_back(d);
            }
        }
        RunChildren(n, [&](Node *ch) { ScanCalls(ch, from, uses); });
    }

    void BuildCallGraph() {
        map<FnSpec *, int> uses;
        for (auto sp : ast.fnspecs)
            if (sp->live && sp->body) ScanCalls(sp->body, sp, uses);
        ast.ForEachRootTree([&](Node *n) { ScanCalls(n, nullptr, uses); });
        // The optimizer's count is the authority on how a specialization is
        // reached: a use this scan did not see is one it cannot describe.
        // An export's C wrapper passes whatever its C caller does.
        for (auto sp : ast.fnspecs)
            if (sp->live && (uses[sp] != sp->uses || sp->sf->isexport)) opaquesites.insert(sp);
        set<FnSpec *> visited;
        for (auto sp : ast.fnspecs) if (sp->live) CalleesFirst(sp, visited);
    }

    void CalleesFirst(FnSpec *sp, set<FnSpec *> &visited) {
        if (!visited.insert(sp).second) return;
        for (auto c : callees[sp]) CalleesFirst(c, visited);
        calleesfirst.push_back(sp);
    }

    // One body's effects given its callees' current summaries: the
    // kills-only walk, recording.
    Effects SummarizeSpec(FnSpec *sp) {
        SetupSpec(sp);
        Effects e;
        effsum = &e;
        flow = Flow {};
        mode = M_KILLS;
        Walk(sp->body);
        mode = M_JUDGE;
        effsum = nullptr;
        return e;
    }

    // Effect summaries for every live specialization, to a fixpoint: a
    // body's summary only grows as its callees' do, so a round that changes
    // nothing is the answer, and recursion converges the same way from
    // empty. An extern fn (§7.10) has no body to walk: it may resize or
    // write whatever it is handed by reference, unless it is declared pure,
    // and reaches nothing else.
    void ComputeEffects() {
        for (auto sp : ast.fnspecs) {
            if (!sp->live && !unoptimized) continue;
            auto &e = effects[sp];
            if (sp->body || sp->sf->ispure) continue;
            for (size_t j = 0; j < sp->argtypes.size(); j++)
                if (sp->argtypes[j]->kind == TY_REF) {
                    e.params.insert((int)j);
                    e.intparams.insert((int)j);
                }
        }
        // The walk that last took each summary, and the one that last changed it.
        map<FnSpec *, int> taken, grew;
        auto walks = 0;
        for (auto changed = true; changed;) {
            changed = false;
            for (auto sp : calleesfirst) {
                ast.CheckCancel();
                if (!sp->body) continue;
                // A body has more to say only where a callee has since.
                auto &at = taken[sp];
                if (at && none_of(callees[sp].begin(), callees[sp].end(),
                                  [&](FnSpec *c) { return grew[c] >= at; })) continue;
                at = ++walks;
                auto e = SummarizeSpec(sp);
                auto &cur = effects[sp];
                e.Merge(cur);
                if (!(e == cur)) {
                    cur = e;
                    grew[sp] = walks;
                    changed = true;
                }
            }
        }
    }

    // Fresh state plus the prescan for the global initializers, each walked
    // as a tree of its own. They need their own prescan once a body's places
    // have been discarded, including places a call can invalidate.
    void SetupRootTrees() {
        ResetSpecState();
        IndexPlaces();
        ast.ForEachRootTree([&](Node *n) { Mark(n); });
    }

    // Seeds gge0 from the globals' initializers, then drops every candidate
    // some write fails to preserve, in a live body or in a global's
    // initializer. The candidates are assumed while checking each write
    // (ordinary induction: the initializer is the base case, every write
    // the step), all of them at once: a write checked by another candidate
    // that some write then drops is checked again, in rounds until none is.
    void ValidateGlobalInvariants() {
        for (auto g : ast.globals) {
            if (g->defs.size() != 1 || g->inits.size() != 1) continue;
            auto v = g->defs[0];
            if (!IntBaseVar(v)) continue;
            auto lit = Is<IntLit>(g->inits[0]);
            gge0[v] = lit && !lit->uns && lit->val >= 0;
        }
        if (gge0.empty()) return;
        // Any address-taking anywhere admits writes this pass cannot see:
        // SummarizeSpec marked every live body, and SetupRootTrees marks the roots.
        SetupRootTrees();
        for (auto &[v, ok] : gge0) if (gaddr.count(v)) ok = false;
        // Walks one tree recording; whether a write in it dropped a candidate.
        auto check = [&](Node *n) {
            cands.clear();
            ge0.clear();
            // The inductive hypothesis: every candidate standing (seedglobals).
            seedglobals = true;
            mode = M_RECORD;
            flow = Flow {};
            Walk(n);
            mode = M_JUDGE;
            seedglobals = false;
            auto dropped = false;
            for (auto &[v, c] : cands) {
                auto it = gge0.find(v);
                if (it != gge0.end() && it->second && !c.ge0) {
                    it->second = false;
                    dropped = true;
                }
            }
            return dropped;
        };
        auto live = [&] {
            for (auto &[v, ok] : gge0) if (ok) return true;
            return false;
        };
        for (auto dropped = true; dropped && live();) {
            dropped = false;
            SetupRootTrees();
            ast.ForEachRootTree([&](Node *n) { dropped = check(n) || dropped; });
            for (auto sp : ast.fnspecs) {
                ast.CheckCancel();
                if (!sp->live || !sp->body) continue;
                // Every write that can drop a candidate notes the global in
                // the body's effect summary, so a body whose summary names
                // none of the live candidates has nothing to check.
                auto &eff = effects[sp];
                auto here = eff.intopaque;
                for (auto &[v, ok] : gge0) here = here || (ok && eff.intvars.count(v));
                if (!here) continue;
                SetupSpec(sp);
                dropped = check(sp->body) || dropped;
            }
        }
        ge0.clear();
        cands.clear();
    }

    void RunAll() {
        for (auto t : ast.alltypes)
            if (IsIndexT(t) && t->ix->arr) indexarrays.insert(t->ix->arr);
        FindNamedVars();
        ClaimSpans(checkfree);
        ClaimSpans(abortfree);
        BuildCallGraph();
        SettleNamedRefs();
        FindClauses();
        VerifiedSpecs(checkfree);
        VerifiedSpecs(abortfree);
        ComputeEffects();
        ValidateGlobalInvariants();
        // Callers first: a specialization's entry facts come from its call
        // sites, which have to have been judged.
        for (auto it = calleesfirst.rbegin(); it != calleesfirst.rend(); ++it) {
            ast.CheckCancel();
            if ((*it)->live && (*it)->body) RunSpec(*it);
        }
        // Global initializers: judged with no surrounding context.
        judging = nullptr;
        SetupRootTrees();
        mode = M_JUDGE;
        ast.ForEachRootTree([&](Node *n) {
            flow = Flow {};
            Walk(n);
        });
        for (auto r : ast.foldedreqs) JudgeAtCall(r->call, r, r->here, true, 0);
        SettleClauses();
    }

    // ------------------------------------------------------------------
    // --bce-test: verify `// bce:elide` and `// bce:keep` source annotations
    // (every check on such a line must have the annotated outcome).

    // The loops judged for independent iterations (LoopDeps), with what refused
    // each that is not: `sp` null in a global initializer.
    struct LoopVerdict { FnSpec *sp; ForLoop *f; string why; };
    vector<LoopVerdict> loops;
    map<pair<int, int>, pair<int, int>> loopout;   // (file, line) -> (independent, not).
    void JudgeLoop(ForLoop *f);

    int VerifyAnnotations() {
        auto fails = 0;
        for (size_t fi = 0; fi < ast.sources.size(); fi++) {
            auto &src = *ast.sources[fi].second;
            auto line = 1;
            size_t pos = 0;
            while (pos <= src.size()) {
                auto eol = src.find('\n', pos);
                auto len = (eol == string::npos ? src.size() : eol) - pos;
                auto sv = string_view(src).substr(pos, len);
                auto verify = [&](const char *elide, const char *keep, const auto &out,
                                  bool any = false) {
                    auto want = sv.find(elide) != string_view::npos  ? elide
                                : sv.find(keep) != string_view::npos ? keep
                                                                     : nullptr;
                    if (!want) return;
                    auto it = out.find({ (int)fi, line });
                    auto el = it == out.end() ? 0 : it->second.first;
                    auto kp = it == out.end() ? 0 : it->second.second;
                    if (want == elide ? el > 0 && kp == 0 : kp > 0 && (any || el == 0)) return;
                    fprintf(stderr, "bce-test: %s:%d: annotated %s, but %d elided / %d kept\n",
                            ast.sources[fi].first.c_str(), line, want, el, kp);
                    fails++;
                };
                verify("bce:elide", "bce:keep", lineout);
                verify("abort:elide", "abort:keep", abortout);
                verify("indep:yes", "indep:no", loopout);
                // One conjunct a call leaves open leaves the call open.
                verify("requires:met", "requires:open", siteout, true);
                if (eol == string::npos) break;
                pos = eol + 1;
                line++;
            }
        }
        return fails;
    }
};

// ---------------------------------------------------------------------------
// BceMark: the prescan, one override per node kind that contributes to it.
// The default recurses over Children, which is all a node whose only role is
// to hold subexpressions needs.

inline void Node::BceMark(BCE &b) { Children([&](Node *ch) { b.Mark(ch); }); }

inline void Ident::BceMark(BCE &b) { b.NoteVar(vdef); }

inline void Unary::BceMark(BCE &b) {
    if (op == T_BITAND) b.MarkAddr(child);
    Node::BceMark(b);
}

inline void Dot::BceMark(BCE &b) {
    if (member == B_LEN) b.NotePlace(obj);
    Node::BceMark(b);
}

inline void Call::BceMark(BCE &b) {
    for (auto p : fvparams) b.NoteOwn(p);
    if (builtin == B_REPLACE) {
        // An exchanged integer can change independently of the explicit
        // assignments the loop and unsigned-range prescans recognize.
        auto place = ArgNodes()[0];
        if (Is<Ident>(place) && place->exprtype && place->exprtype->kind == TY_INT) b.MarkAddr(place);
    }
    if (!fmtspecs.empty()) {
        auto writesref = false;
        for (auto &fs : fmtspecs) {
            auto sp = fs.second;
            writesref = writesref ||
                        (sp && sp->argtypes.size() > 1 && sp->argtypes[1]->kind == TY_REF &&
                         !sp->argtypes[1]->cq && sp->roots.size() > 1 && sp->roots[1].writable);
        }
        if (writesref) {
            auto an = ArgNodes();
            for (size_t i = builtin == B_FORMAT ? 1 : 0; i < an.size(); i++) b.MarkAddr(an[i]);
        }
    }
    if (builtin < 0 && !fvbody) b.MarkCall(this);
    RunChildren(this, [&](Node *ch) { b.Mark(ch); });
}

inline void Index::BceMark(BCE &b) {
    b.NotePlace(obj);
    b.NoteRel(obj, idx);
    Node::BceMark(b);
}

inline void SliceExpr::BceMark(BCE &b) {
    b.NotePlace(obj);
    b.NoteRel(obj, lo);
    b.NoteRel(obj, hi);
    Node::BceMark(b);
}

inline void MatchExpr::BceMark(BCE &b) {
    for (auto &arm : arms) {
        if (arm.pat.byref) b.MarkAddr(scrutinee);
        b.NoteVar(arm.binder);
        b.NoteOwn(arm.binder);
    }
    Node::BceMark(b);
}

inline void ForLoop::BceMark(BCE &b) {
    if ((iterkind == IK_ARRAY || iterkind == IK_SLICE) && !vdef->copybind) b.MarkAddr(iter);
    b.NoteVar(vdef);
    b.NoteVar(idxdef);
    b.NoteOwn(vdef);
    b.NoteOwn(idxdef);
    if (suspends) {
        b.NoteVar(coroctr);
        b.NoteVar(coroend);
        b.NoteVar(coroindex);
        b.NoteOwn(coroctr);
        b.NoteOwn(coroend);
        b.NoteOwn(coroindex);
    }
    Node::BceMark(b);
}

inline void VarDecl::BceMark(BCE &b) {
    for (auto d : defs) {
        b.NoteVar(d);
        b.NoteOwn(d);
    }
    if (defs.size() == 1 && inits.size() == 1 && defs[0]) {
        auto d = defs[0];
        b.wdecl.insert(d);
        auto init = inits[0];
        if (!d->isvar && !d->componentowner && d->type && IsRefOrSlice(d->type))
            b.boundviews[d] = init;
        if (auto u = Is<Unary>(init); u && u->op == T_BITAND) init = u->child;
        if (auto id = Is<Ident>(init); id && id->vdef && id->vdef != d &&
            !id->vdef->componentowner && d->type && !d->isvar && d->type->kind == TY_REF &&
            !d->type->ref->optional && d->type->ref->sub->kind == TY_ARRAY &&
            d->type->ref->sub->arr->akind != A_FIXED) {
            auto av = id->vdef;
            if (av->type && (av->type->kind == TY_ARRAY ||
                             (!av->isvar && av->type->kind == TY_REF && !av->type->ref->optional &&
                              av->type->ref->sub->kind == TY_ARRAY)))
                b.boundarr[d] = av;
        }
    } else {
        for (auto d : defs) if (d) b.wbad.insert(d);
    }
    Node::BceMark(b);
}

inline void Assign::BceMark(BCE &b) {
    if (auto id = Is<Ident>(lval); id && id->vdef && !pointee) {
        auto v = id->vdef;
        auto lit = Is<IntLit>(rhs);
        if (op == T_ASSIGN) {
            b.wkinds[v].setw = true;
        } else if ((op == T_PLUSEQ || op == T_MINUSEQ) && lit && !lit->uns &&
                   BCE::SmallOff(lit->val)) {
            // A step the walk shifts by, whose recording checks it cannot
            // wrap (RecordShift); a larger literal is a sum, as below.
            auto c = op == T_PLUSEQ ? lit->val : -lit->val;
            (c >= 0 ? b.wkinds[v].inc : b.wkinds[v].dec) = true;
        } else if (BCE::IsUnitStep(this, v)) {
            b.wkinds[v].inc = true;
        } else if (BCE::CompoundOp(op) != T_ASSIGN && !BCE::WritesVar(rhs, v)) {
            b.wkinds[v].setw = true;   // v = v op rhs (Assign::BceWalk).
        } else {
            b.wbad.insert(v);
        }
    }
    Node::BceMark(b);
}

inline void IncDec::BceMark(BCE &b) {
    if (auto id = Is<Ident>(lval); id && id->vdef &&
        (!id->vdef->type || id->vdef->type->kind != TY_REF))
        (op == T_INC ? b.wkinds[id->vdef].inc : b.wkinds[id->vdef].dec) = true;
    Node::BceMark(b);
}

// ---------------------------------------------------------------------------
// BceWalk: the analysis proper, one override per node kind that carries facts,
// kills, or a bounds check. The default evaluates the children left to right
// and falls through, which is exactly right for every operand-holding node.

inline bool Node::BceWalk(BCE &b) {
    Children([&](Node *ch) { b.Walk(ch); });
    return true;
}

// A function-value template is never analyzed: the checked instance reached
// through its call site is (Call::BceWalk).
inline bool FunVal::BceWalk(BCE &) { return true; }

inline bool Binary::BceWalk(BCE &b) {
    if ((op == T_ANDAND || op == T_OROR) && b.mode != BCE::M_KILLS) {
        // The right side runs only when the left settled it one way, so its
        // facts and effects merge against the short-circuit path.
        b.Walk(left);
        BCE::Doubt mayrun(b, b.Weighing() && (b.HasKillEffects(left) ||
                                              !b.ProbeCondition(left, op == T_ANDAND)));
        auto after = b.flow;
        if (b.mode == BCE::M_JUDGE && !b.probing) b.ProbeRight(this);
        // Like an if/while condition, a short-circuit operand may have
        // compared an earlier read against a later state-changing call. A
        // probe takes no facts from the left (ProbeRight).
        if (!b.probing && !b.HasKillEffects(left)) b.CondFacts(left, op == T_ANDAND);
        b.Walk(right);
        b.flow = b.Meet(after, b.flow);
        return true;
    }
    b.Walk(left);
    auto gen = b.nextgen;
    b.Walk(right);
    if (b.mode != BCE::M_KILLS && b.nextgen != gen)
        b.effectfulterms.insert(this);
    if (op == T_DIV || op == T_MOD || op == T_SHR) b.JudgeUnsigned(this);
    if (op == T_DIV || op == T_MOD) b.RefuteDivision(this, op, right);
    return true;
}

inline bool Index::BceWalk(BCE &b) {
    b.Walk(obj);
    auto lent = b.mode == BCE::M_KILLS ? BCE::Term {}
                : Is<SliceExpr>(obj)   ? b.slicelen
                                       : b.LenTermOf(obj);
    auto gen = b.nextgen;
    b.Walk(idx);
    // The receiver is evaluated before its index. A rebind or growth in
    // the index must not replace that earlier receiver's length proof:
    // every such change bumps the receiver's place, so its length is the
    // one compared only while that generation is still current. Other
    // kills in the index (an inlined call's own locals) leave it alone.
    if (lent.b.kind == BCE::BK_LEN && !(lent.b == b.LenBase(lent.b.id))) lent = BCE::Term {};
    // A slice such as a[..n] can have n itself as its length term.
    // ShiftCore reinterprets that base in place when the index steps n.
    if (lent.b.kind == BCE::BK_VAR && b.nextgen != gen) lent = BCE::Term {};
    b.JudgeIndex(this, lent);
    return true;
}

inline bool AsCast::BceWalk(BCE &b) {
    b.Walk(child);
    if (totype && totype->ix) b.JudgeIndexCast(this);
    return true;
}

inline bool SliceExpr::BceWalk(BCE &b) {
    auto kills = b.mode == BCE::M_KILLS;
    b.Walk(obj);
    // The runtime check compares against a length snapshot taken before the
    // bound expressions run, and each bound against the state it is evaluated
    // in; capture all three at those moments.
    auto lent = kills ? BCE::Term {} : b.LenTermOf(obj);
    b.slicelen = BCE::Term {};
    b.Walk(lo);
    auto lot = kills ? BCE::Term {}
                     : b.SliceBound(lo, lo_from_end, lent,
                                    BCE::Term { true, BCE::Zero(), 0 });
    auto gen = b.nextgen;
    b.Walk(hi);
    auto hit = kills ? BCE::Term {} : b.SliceBound(hi, hi_from_end, lent, lent);
    // Evaluating the upper bound may have re-pinned what the lower one names,
    // in which case the captured term no longer denotes the value compared.
    if (b.nextgen != gen) lot = BCE::Term {};
    // Judged before anything a completed slice proves is stated: the facts of
    // its length (0 <= hi - lo <= hi) hold only once this check has passed.
    if (b.mode == BCE::M_JUDGE) b.JudgeSlice(this, lent, lot, hit);
    else if (b.mode == BCE::M_REFUTE) {
        if (b.SliceWithin(lent, lot, hit)) nobc = true;
        b.RefuteSlice(this, lent, lot, hit);
    }
    if (!kills) {
        b.slicelen = b.SliceLenTerm(lot, hit);
        // A completed slice has 0 <= lo <= hi <= len.
        b.CheckedFacts(lot, BCE::Term {}, 0);
        b.CheckedFacts(hit, lent, 0);
        if (lot.ok && hit.ok) b.AddFactB(lot.b, hit.b, BCE::SatSub(hit.off, lot.off));
    }
    return true;
}

// A value the analysis does not follow is written to the place lval: what
// an assignment of it kills (Assign::BceWalk), for the builtins that
// exchange a linear value where it lies (take, replace).
inline void BceUnknownWrite(BCE &b, Node *lval) {
    auto lt = lval->exprtype;
    if (lt && lt->kind == TY_REF) {
        auto ch = b.ChainOf(lval);
        if (Is<Ident>(lval) && ch.kind == BCE::CH_OK) {
            b.RebindKill(ch.root);
            return;
        }
        auto [k, u] = b.ChainUlt(lval, true);
        b.RefSlotWriteKill(k, u, ch.root);
        return;
    }
    if (auto id = Is<Ident>(lval)) {
        auto v = id->vdef;
        if (!v) return;
        auto t = v->type;
        if (t && t->kind == TY_INT) b.VarKillWrite(v);
        else if (t && t->kind == TY_SLICE) b.SlotWriteKill(BCE::UK_OWNED, v);
        else if (t && t->kind != TY_FLT && t->kind != TY_BOOL)
            b.StorageWriteKill(BCE::UK_OWNED, v, v);
        return;
    }
    b.CompoundLvalWriteKill(lval);
}

// A struct moved out of its variable leaves the linear slices there empty
// (TypeCheck::ConsumeVar): a write of the variable's storage.
inline bool Ident::BceWalk(BCE &b) {
    if (linearmove && vdef) b.StorageWriteKill(BCE::UK_OWNED, vdef, vdef);
    return true;
}

inline bool Call::BceWalk(BCE &b) {
    if (lowered) return b.Walk(lowered);
    Node *recv = nullptr;
    // A call into user code is a site (RecordSite): each integer argument's
    // term is sampled as it is evaluated, a slice argument's length as its
    // bounds state it. The C backend may read a plain variable argument
    // after a later argument's call has run, and each length was read at its
    // own argument, so both are only trusted when evaluating the arguments
    // moved nothing.
    auto site = b.mode == BCE::M_JUDGE && builtin < 0 && !fvbody && (spec || !dispatch.empty());
    // A direct call can supply a result through its clause or its body.
    auto claused = b.mode != BCE::M_KILLS && b.HasClause(this);
    auto promised = b.mode != BCE::M_KILLS && builtin < 0 && !fvbody && spec &&
                    (!spec->promises.empty() || (b.Judges() && b.Chooses(spec)));
    vector<BCE::Term> ints, slens, vals;
    auto gen0 = b.nextgen;
    auto lens = builtin == B_MOVE_FROM && b.Judges();
    auto walkarg = [&](Node *a) {
        b.Walk(a);
        if (lens) slens.push_back(Is<SliceExpr>(a) ? b.slicelen : BCE::Term {});
        if (!site && !claused && !promised) return;
        auto t = a->exprtype;
        auto isint = BCE::MachineInt(t);
        auto it = isint ? b.TermOf(a) : BCE::Term {};
        ints.push_back(isint && b.NoWrap(it, t->intstorage) ? it : BCE::Term {});
        if (claused || promised) {
            // A u64's term is a value the analysis has placed in i64's range.
            auto u64 = t && t->kind == TY_INT && t->intstorage == IS_U64;
            auto ut = u64 ? b.TermOf(a) : BCE::Term {};
            vals.push_back(u64 && b.NonNegTerm(ut) ? ut : ints.back());
        }
        slens.push_back(Is<SliceExpr>(a) ? b.slicelen : BCE::Term {});
    };
    if (auto d = Is<Dot>(callee)) {
        recv = d->obj;
        walkarg(recv);
        if (!fmtspecs.empty() && builtin != B_FORMAT) b.KillRendering();
    }
    // A push, append, resize or pop_n changes the array its receiver named
    // when it was evaluated, ahead of the other arguments (codegen resolves
    // the receiver first). Once those arguments move the receiver's place --
    // a rebind on its path, a length change -- the place may name another
    // array, so the operation only kills and states no length. The place is
    // named before the arguments are walked, since kills only reach places
    // that exist.
    auto pinrecv = b.mode != BCE::M_KILLS &&
                   (builtin == B_PUSH || builtin == B_APPEND || builtin == B_RESIZE ||
                    builtin == B_POP_N);
    auto recvpid = -1, recvgen = 0;
    auto pin = [&](Node *rn) {
        recvpid = b.PlaceOf(rn);
        if (recvpid >= 0) recvgen = b.LenBase(recvpid).gen;
    };
    if (pinrecv && recv) pin(recv);
    // The generation just after each argument: a later argument that moves
    // anything leaves an earlier sample describing a different state.
    vector<decltype(b.nextgen)> argsgen;
    for (auto a : args) {
        walkarg(a);
        if (!fmtspecs.empty()) b.KillRendering();
        argsgen.push_back(b.nextgen);
        if (pinrecv && !recv && argsgen.size() == 1) pin(a);
    }
    auto recvmoved = recvpid >= 0 && b.LenBase(recvpid).gen != recvgen;
    auto moved = (site || claused || promised) && b.nextgen != gen0;
    if (moved) {
        for (auto &t : ints) t = BCE::Term {};
        for (auto &t : slens) t = BCE::Term {};
    }
    if (builtin >= 0) {
        if (defaultinit) {
            // Array defaults and pool fills execute zero or many times.
            // Judge their code without entry facts, then retain only kills.
            if (builtin != B_DEFAULT || rettypes[0]->kind == TY_ARRAY) {
                if (b.mode != BCE::M_KILLS) {
                    auto saved = b.Afresh();
                    b.loopdepth++;
                    BCE::Doubt mayrun(b, true);
                    b.Walk(defaultinit);
                    b.loopdepth--;
                    b.flow = std::move(saved);
                }
                b.StripKills(defaultinit);
            } else b.Walk(defaultinit);
        }
        for (auto &fs : fmtspecs) b.RenderMeets(this, fs.second);
        if (b.mode == BCE::M_REFUTE) b.NoteLiveCall(this);
        auto rn = recv ? recv : (args.empty() ? nullptr : args[0]);
        // The first non-receiver argument, in either call spelling.
        auto arg0 = recv ? (args.empty() ? nullptr : args[0])
                         : (args.size() > 1 ? args[1] : nullptr);
        switch (builtin) {
            case B_TAKE: case B_REPLACE:
                // Each stores another value in its place: an empty one, or
                // its argument.
                if (rn) BceUnknownWrite(b, rn);
                break;
            case B_MOVE_FROM:
                // The copy writes the slice captured before the source ran.
                // A source-side rebind can give the receiver another target.
                if (b.HasKillEffects(arg0))
                    b.StorageWriteKill(BCE::UK_OPAQUE, nullptr, nullptr);
                else {
                    auto lent = [&](size_t i, Node *n) {
                        return Is<SliceExpr>(n) ? slens[i] : b.LenTermOf(n);
                    };
                    auto dt = lens && b.nextgen == gen0 ? lent(0, rn) : BCE::Term {};
                    auto st = dt.ok ? lent(1, arg0) : BCE::Term {};
                    if (lens) b.JudgeAbort(this, st.ok && b.Query(dt.b, st.b, BCE::SatSub(st.off, dt.off)) &&
                                                     b.Query(st.b, dt.b, BCE::SatSub(dt.off, st.off)),
                                           AB_LENGTH, [&] {
                        return cat("nothing shows that ", b.SourceText(rn), " and ", b.SourceText(arg0),
                                   " are of the same length");
                    });
                    b.KillArgStorage(rn);
                }
                break;
            case B_PUSH:
                if (b.mode >= BCE::M_JUDGE && BCE::IsLimited(rn)) {
                    auto lt = recvmoved ? BCE::Term {} : b.LenTermOf(rn);
                    if (lt.ok) lt.off++;
                    if (b.mode == BCE::M_REFUTE) b.RefuteGrowth(this, "push", rn, lt);
                    if (b.Judges()) b.JudgeAbort(this, b.WithinCap(rn, lt), AB_CAPACITY, [&] {
                        return b.WhyFull(rn, cat(b.SourceText(rn), ".len + 1"));
                    });
                }
                if (recvmoved) b.GrowShrinkKill(rn, 0);
                else b.GrowShrinkKill(rn, 1, 1);
                break;
            case B_APPEND: {
                auto st = arg0 ? b.LenTermOf(arg0) : BCE::Term {};
                if (b.mode >= BCE::M_JUDGE && BCE::IsLimited(rn)) {
                    auto lt = recvmoved ? BCE::Term {} : b.LenTermOf(rn);
                    if (b.mode == BCE::M_REFUTE) b.RefuteGrowth(this, "append", rn, b.LeastSum(lt, st));
                    if (b.Judges()) b.JudgeAbort(this, b.RoomFor(rn, lt, st), AB_CAPACITY, [&] {
                        return b.WhyFull(rn, cat(b.SourceText(rn), ".len + ", b.SourceText(arg0), ".len"));
                    });
                }
                if (recvmoved) b.GrowShrinkKill(rn, 0);
                else b.GrowShrinkKill(rn, 1, st.ok && st.b.kind == BCE::BK_ZERO ? st.off
                                                                               : INT64_MIN);
                break;
            }
            case B_ALLOC_INDEX: case B_ALLOC_REF: case B_ALLOC_SLICE: case B_REALLOC_SLICE:
                b.GrowShrinkKill(rn, 1, INT64_MIN, true);
                break;
            case B_FORMAT:
                b.GrowShrinkKill(rn, 1);
                break;
            case B_TO_BYTES:
                // to_bytes(a, out) appends the image to `out`, which is the
                // argument rather than the receiver; the one-argument form
                // builds a fresh value and grows nothing.
                if (arg0) b.GrowShrinkKill(arg0, 1);
                break;
            case B_THREAD_WAIT:
                // thread_wait(id, msg) appends the abort's message to msg.
                if (arg0) b.GrowShrinkKill(arg0, 1);
                break;
            case B_POP: {
                // A pop that returns proves its own precondition: popping an
                // empty array aborts (§9.3), so the length was at least one
                // and the new one is exactly one less. Where the facts already
                // put the length at one or more, that check cannot fire.
                auto lt = b.mode == BCE::M_KILLS || !rn ? BCE::Term {} : b.LenTermOf(rn);
                if (b.Judges())
                    b.JudgeAbort(this, lt.ok &&
                                       b.Query(BCE::Zero(), lt.b, BCE::SatSub(lt.off, 1)),
                                 AB_POP, [&] { return cat("nothing shows ", b.SourceText(rn), ".len > 0"); });
                if (b.mode == BCE::M_REFUTE && b.Above(BCE::Term { true, BCE::Zero(), 1 }, lt))
                    b.CanOnlyFail(this, "pop", [&] {
                        return cat("`", b.SourceText(rn), "` is always empty at this point");
                    });
                b.GrowShrinkKill(rn, -1, -1);
                if (lt.ok && lt.b.kind != BCE::BK_ZERO)
                    b.AddFactB(BCE::Zero(), lt.b, lt.off - 1);
                break;
            }
            case B_POP_N: {
                // A completed pop_n proves 0 <= n <= old length, as a pop
                // proves the array was non-empty; a constant n is the exact
                // step down. Both terms are of the state the operation ran
                // in, which a count that moved the receiver no longer is.
                auto fresh = b.mode != BCE::M_KILLS && rn && !recvmoved;
                auto lt = fresh ? b.LenTermOf(rn) : BCE::Term {};
                auto nt = fresh ? b.TermOf(arg0) : BCE::Term {};
                auto k = nt.ok && nt.b.kind == BCE::BK_ZERO && nt.off >= 0 ? nt.off : -1;
                if (b.Judges())
                    b.JudgeAbort(this, lt.ok && b.NonNegTerm(nt) &&
                                       b.Query(nt.b, lt.b, BCE::SatSub(lt.off, nt.off)),
                                 AB_POPN, [&] {
                        return cat("nothing shows ", b.NonNegTerm(nt) ? "" : "0 <= ", b.SourceText(arg0),
                                   " <= ", b.SourceText(rn), ".len");
                    });
                if (b.mode == BCE::M_REFUTE)
                    b.RefuteRange(this, "pop_n", arg0, nt, [&] { return b.SourceText(rn); }, lt, 0);
                b.GrowShrinkKill(rn, -1, k >= 0 ? -k : INT64_MIN);
                b.CheckedFacts(nt, lt, 0);
                break;
            }
            case B_CLEAR: {
                auto pid = b.GrowShrinkKill(rn, -1);
                if (pid >= 0) b.ExactLenIs(pid, BCE::Term { true, BCE::Zero(), 0 });
                break;
            }
            case B_RESIZE: {
                // The count's term is only trusted when the fill value moved nothing.
                size_t ai = recv ? 0 : 1;
                auto countmoved = ai < argsgen.size() && argsgen[ai] != b.nextgen;
                auto nt = b.mode == BCE::M_KILLS || countmoved || recvmoved ? BCE::Term {}
                                                                            : b.TermOf(arg0);
                if (b.mode >= BCE::M_JUDGE) {
                    // Without a fill value it only shrinks.
                    auto lt = recvmoved || countmoved ? BCE::Term {} : b.LenTermOf(rn);
                    auto fill = args.size() > ai + 1;
                    if (b.mode == BCE::M_REFUTE) {
                        b.RefuteRange(this, "resize", arg0, nt, [&] { return b.SourceText(rn); },
                                      fill ? BCE::Term {} : lt, 0);
                        if (fill && BCE::IsLimited(rn)) b.RefuteGrowth(this, "resize", rn, nt);
                    }
                    if (b.Judges()) b.JudgeAbort(this, b.NonNegTerm(nt) &&
                                       (fill || (lt.ok && b.Query(nt.b, lt.b,
                                                                  BCE::SatSub(lt.off, nt.off)))) &&
                                       (!fill || !BCE::IsLimited(rn) || b.WithinCap(rn, nt)),
                                       AB_RESIZE, [&] {
                        auto n = b.SourceText(arg0);
                        auto why = !b.NonNegTerm(nt) ? cat("nothing shows ", n, " >= 0")
                                   : fill            ? b.WhyFull(rn, n)
                                                     : cat("nothing shows ", n, " <= ", b.SourceText(rn), ".len");
                        // One flag covers both of its checks.
                        b.WhyMay(this, AB_CAPACITY, [&] { return why; });
                        return why;
                    });
                }
                auto pid = b.GrowShrinkKill(rn, 0);
                if (pid >= 0) b.ExactLenIs(pid, nt);
                break;
            }
            case B_ASSERT: {
                auto cond = FirstArg();
                auto killfree = b.mode != BCE::M_KILLS && !b.HasKillEffects(cond);
                auto holds = killfree && b.Judges() && (nobc || b.CondProven(cond, true));
                if (req) b.JudgeRequirement(this, holds);
                else b.JudgeAbort(this, holds, AB_ASSERT, [&] {
                    auto left = killfree ? b.Unproven(cond) : b.SourceText(cond);
                    return left == "false" ? string("the `assert` can only fail")
                                           : cat("nothing shows ", left);
                });
                if (killfree && b.mode == BCE::M_REFUTE && !req) b.RefuteAssert(this, cond);
                if (killfree) b.CondFacts(cond, true);
                // A statically false assertion ends the path.
                if (auto bl = Is<BoolLit>(cond); bl && !bl->val) return false;
                break;
            }
            case B_FREE: case B_CHUNK: case B_QLIMIT: {
                if (!b.Judges()) break;
                // `k` against the length or the count above it.
                auto an = ArgNodes();
                auto t = [&](size_t i) { return b.nextgen == gen0 ? b.TermOf(an[i]) : BCE::Term {}; };
                auto kt = t(builtin == B_QLIMIT ? 0 : 1);
                auto lt = builtin == B_FREE    ? (b.nextgen == gen0 ? b.LenTermOf(rn) : BCE::Term {})
                          : builtin == B_CHUNK ? t(2) : BCE::Term {};
                if (builtin == B_QLIMIT)
                    b.JudgeAbort(this, kt.ok && b.CmpAdmissible(kt) &&
                                       b.Query(BCE::Zero(), kt.b, BCE::SatSub(kt.off, 1)),
                                 AB_THREAD, [&] { return cat("nothing shows ", b.SourceText(an[0]), " > 0"); });
                else
                    b.JudgeAbort(this, b.NonNegTerm(kt) && lt.ok && b.CmpAdmissible(lt) &&
                                       b.Query(kt.b, lt.b, BCE::SatSub(BCE::SatSub(lt.off, kt.off), 1)),
                                 builtin == B_FREE ? AB_INDEX : AB_CHUNK, [&] {
                        return cat("nothing shows ", b.NonNegTerm(kt) ? "" : "0 <= ", b.SourceText(an[1]), " < ",
                                   builtin == B_FREE ? cat(b.SourceText(rn), ".len") : b.SourceText(an[2]));
                    });
                break;
            }
            case B_ABORT:
                if (b.mode == BCE::M_JUDGE && !b.probing && b.Infeasible()) nobc = true;
                return false;   // The program ends here (§9.3).
            case B_EXIT:
                return false;
            default:
                break;   // len/cap/print/free/queues/threads: no tracked effect.
        }
        return true;
    }
    if (fvbody) {
        // The function value is this body's own code, bound to the call's
        // arguments: its checks are judged from scratch (it runs inside the
        // callee, possibly repeatedly and after arbitrary callee effects),
        // and its kills are exactly its own.
        if (b.mode != BCE::M_KILLS) {
            auto saved = b.Afresh();
            b.loopdepth++;
            for (auto p : fvparams) if (p) b.BumpVar(p, false);   // Re-bound per call.
            BCE::Doubt mayrun(b, true);
            b.Walk(fvbody);
            b.loopdepth--;
            b.flow = std::move(saved);
        }
        for (auto p : fvparams) if (p) b.BumpVar(p, false);
        b.StripKills(fvbody);
        return true;
    }
    if (site) b.RecordSite(this, ArgNodes(), ints, slens, moved);
    // A call that can only fail promises nothing: what follows it is judged by
    // itself, not as if a run never got there.
    if (claused && !b.CallMeets(this, ArgNodes(), vals, slens, moved)) promised = false;
    if (b.mode == BCE::M_REFUTE) b.NoteLiveCall(this);
    BCE::PassedArgs given;
    if (promised) given = b.ArgsOf(this, spec, ArgNodes(), vals, slens, moved);
    b.CallKills(this);
    if (promised) b.Grant(this, ArgNodes(), std::move(given), moved);
    // Its body, or a block it was passed, may return from this one.
    if (b.Weighing() && (!spec || !spec->outerexits.empty())) b.mayhaveleft = true;
    return b.mode != BCE::M_REFUTE || !NeverReturns();
}

inline bool Block::BceWalk(BCE &b) {
    auto fell = true;
    auto defers = false;
    auto ndeferred = b.deferred.size();
    size_t entered = 0;
    for (size_t i = 0; i < stmts.size(); i++) {
        auto st = stmts[i];
        defers = defers || Is<Defer>(st);
        entered = i + 1;
        fell = b.Walk(st);
        if (!fell) break;
    }
    if (fell) {
        fell = b.Walk(tail);
    } else if (b.mode == BCE::M_JUDGE && !b.probing) {
        for (auto i = entered; i < stmts.size(); i++) b.NeverRuns(stmts[i]);
        b.NeverRuns(tail);
    }
    // Entered deferred bodies run as the block exits, including via a
    // trailing return inside an inlined call (Defer::BceWalk).
    if (defers)
        for (size_t i = 0; i < entered; i++)
            if (auto d = Is<Defer>(stmts[i])) b.StripKills(d->body);
    b.deferred.resize(ndeferred);
    return fell;
}

inline bool IfExpr::BceWalk(BCE &b) {
    b.Walk(cond);
    if (b.mode == BCE::M_KILLS) {
        b.Walk(thenb);
        b.Walk(elseb);
        return true;
    }
    auto killfree = !b.HasKillEffects(cond);
    // Both outcomes are read here, before a write in the first branch
    // advances the generation the condition's terms are good for.
    auto base = b.flow;
    auto surethen = true, sureelse = true;
    if (killfree) {
        b.CondFacts(cond, false);
        if (b.Weighing()) surethen = b.Infeasible();
        std::swap(base, b.flow);
        b.CondFacts(cond, true);
        if (b.Weighing()) sureelse = b.Infeasible();
    } else if (b.Weighing()) {
        surethen = sureelse = false;
    }
    auto walk = [&](Node *branch, bool sure) {
        BCE::Doubt mayrun(b, !sure);
        return b.Walk(branch);
    };
    auto fellthen = walk(thenb, surethen);
    auto thenf = std::move(b.flow);
    b.flow = std::move(base);
    auto fellelse = walk(elseb, sureelse);
    // An earlier walk's value base, which this one replaces or drops.
    b.derived.erase(this);
    if (fellthen && !fellelse) { b.flow = std::move(thenf); return true; }
    if (!fellthen && fellelse) return true;   // b.flow is already the else path.
    if (!fellthen && !fellelse) return false;
    // TermOf reads the value back while no generation has advanced.
    auto val = b.MeetValues(elseb ? exprtype : nullptr, std::move(thenf),
                            [&] { return b.TermOf(thenb); }, [&] { return b.TermOf(elseb); });
    if (val.ok) b.derived[this] = { val, b.nextgen };
    return true;
}

inline bool MatchExpr::BceWalk(BCE &b) {
    b.Walk(scrutinee);
    if (b.mode == BCE::M_KILLS) {
        for (auto &arm : arms) {
            if (arm.binder) b.BumpVar(arm.binder, false);   // Re-bound per execution.
            b.Walk(arm.body);
        }
        return true;
    }
    auto st = b.TermOf(scrutinee);
    auto stt = scrutinee->exprtype;
    auto admissible = st.ok && b.CmpAdmissible(st) && stt && stt->kind == TY_INT &&
                      stt->intstorage != IS_U64;
    auto base = b.flow;
    BCE::Doubt mayrun(b, true);
    BCE::Flow acc;
    auto anyfell = false;
    for (auto &arm : arms) {
        b.flow = base;
        if (admissible && arm.pat.kind != P_WILDCARD) {
            // Several values and ranges bound the scrutinee by their hull.
            auto at = [](int64_t v) { return BCE::Term { true, BCE::Zero(), v }; };
            auto lo = arm.ranges[0].lo, hi = arm.ranges[0].hi;
            for (auto &r : arm.ranges) {
                lo = std::min(lo, r.lo);
                hi = std::max(hi, r.hi);
                // The arms after this one run for none of them.
                b.StateOutside(st, at(r.lo), at(r.hi));
            }
            std::swap(base, b.flow);
            b.StateLe(at(lo), st, 0);
            b.StateLe(st, at(hi), 0);
        }
        if (b.Walk(arm.body)) {
            if (!anyfell) acc = std::move(b.flow);
            else acc = b.Meet(acc, b.flow);
            anyfell = true;
        }
    }
    if (!anyfell) { b.flow = std::move(base); return false; }
    b.flow = std::move(acc);
    return true;
}

inline bool EarlyBlock::BceWalk(BCE &b) {
    if (b.mode == BCE::M_KILLS) {
        b.Walk(body);
        return true;
    }
    if (!b.HasBreaks(body)) return b.Walk(body);
    auto entry = b.flow;
    b.Walk(body);
    b.flow = std::move(entry);
    b.StripKills(body);
    return true;
}

inline bool While::BceWalk(BCE &b) {
    b.loopdepth++;
    if (b.mode == BCE::M_KILLS) {
        b.Walk(cond);
        b.Walk(body);
        b.loopdepth--;
        return true;
    }
    auto lv = b.PrepLoopViews(body, cond);
    auto stable = b.mode == BCE::M_REFUTE && !b.HasKillEffects(cond);
    if (stable && b.ProbeCondition(cond, false)) {
        // The first test already ends the loop.
        b.Walk(cond);
        b.CondFacts(cond, false);
        b.loopdepth--;
        return true;
    }
    auto once = stable && !b.HasIterationJumps(cond) ? b.ExitsOnEntry(body) : nullptr;
    BCE::Doubt mayrun(b, b.Weighing() && !(stable && b.ProbeCondition(cond, true)));
    set<int> kills;
    auto kptr = !lv.Empty() ? &kills : nullptr;
    b.StripKills(cond, kptr);
    if (!once) b.StripKills(body, kptr);
    if (b.mode == BCE::M_JUDGE) BCE::FinishLoopViews(lv, kills, hoistrefs, hoistfields);
    // A break in the condition leaves with only part of it run, where what
    // its evaluation states need not hold yet: only the state at the top of
    // an iteration does.
    auto condbreaks = b.HasBreaks(cond);
    auto top = condbreaks ? b.flow : BCE::Flow {};
    b.Walk(cond);
    auto exitf = b.flow;
    auto killfree = !b.HasKillEffects(cond);
    auto breaks = condbreaks || b.HasBreaks(body);
    if (killfree) {
        // As for an if, the exit's facts are read before the body's writes.
        if (!breaks || once) {
            b.CondFacts(cond, false);
            std::swap(exitf, b.flow);
        }
        b.CondFacts(cond, true);
    }
    // Left by the first test, or by the jump the body starts with.
    if (Is<Break>(once)) exitf = b.Meet(exitf, b.flow);
    b.Walk(body);
    if (condbreaks) {
        b.flow = std::move(top);
    } else {
        b.flow = std::move(exitf);
        // A break in the body leaves after any part of it ran, which may have
        // moved what the condition's evaluation stated. The loop depth still
        // counts a redeclaration in the body as a kill, as at entry.
        if (breaks && !once) b.StripKills(body);
    }
    b.loopdepth--;
    return true;
}

inline bool LoopExpr::BceWalk(BCE &b) {
    b.loopdepth++;
    if (b.mode == BCE::M_KILLS) {
        b.Walk(body);
        b.loopdepth--;
        return true;
    }
    auto lv = b.PrepLoopViews(body, nullptr);
    auto once = b.ExitsOnEntry(body);
    auto entry = once ? b.flow : BCE::Flow {};
    set<int> kills;
    b.StripKills(body, !lv.Empty() ? &kills : nullptr);
    if (b.mode == BCE::M_JUDGE) BCE::FinishLoopViews(lv, kills, hoistrefs, hoistfields);
    auto exitf = once ? entry : b.flow;
    if (once) b.flow = std::move(entry);
    b.Walk(body);
    b.flow = std::move(exitf);
    b.loopdepth--;
    return b.mode != BCE::M_REFUTE || b.HasBreaks(body);
}

inline bool ForLoop::BceWalk(BCE &b) {
    if (b.mode == BCE::M_KILLS) {
        b.Walk(iter);
        b.loopdepth++;
        if (vdef) b.BumpVar(vdef, false);
        if (idxdef) b.BumpVar(idxdef, false);
        b.Walk(body);
        b.loopdepth--;
        return true;
    }
    // Range and count loops compare the variable against loop-entry snapshots,
    // so capture those terms before the body havoc; array and slice loops
    // re-read the length every iteration, so capture after.
    BCE::Term lot, hit;
    if (iterkind == IK_RANGE) {
        if (auto r = Is<RangeExpr>(iter)) {
            // Codegen saves each endpoint when it is evaluated. In particular,
            // the upper endpoint must not replace an earlier lower read.
            // An endpoint is only the term's value where the addition that
            // formed it cannot have wrapped, which is decided in the state
            // it was evaluated in.
            b.Walk(r->lo);
            lot = b.TermOf(r->lo);
            if (!b.CmpAdmissible(lot)) lot = BCE::Term {};
            auto gen = b.nextgen;
            b.Walk(r->hi);
            hit = b.TermOf(r->hi);
            if (!b.CmpAdmissible(hit)) hit = BCE::Term {};
            // A shift keeps its variable's generation, so an upper endpoint
            // that moved anything may have changed what the lower term names.
            if (b.nextgen != gen && lot.b.kind != BCE::BK_ZERO) lot = BCE::Term {};
        }
    } else {
        b.Walk(iter);
        if (iterkind == IK_COUNT) {
            lot = BCE::Term { true, BCE::Zero(), 0 };
            hit = b.TermOf(iter);
            if (!b.CmpAdmissible(hit)) hit = BCE::Term {};
        }
    }
    auto each = iterkind == IK_ARRAY || iterkind == IK_SLICE;
    auto runs = false;
    if (b.mode == BCE::M_REFUTE) {
        auto from = each ? BCE::Term { true, BCE::Zero(), 0 } : lot;
        auto to = each ? b.LenTermOf(iter) : hit;
        if (from.ok && to.ok) {
            // Over nothing: what the body writes stays as it is.
            if (b.Query(to.b, from.b, BCE::SatSub(from.off, to.off))) return true;
            runs = b.Query(from.b, to.b, BCE::SatSub(BCE::SatSub(to.off, from.off), 1));
        }
    }
    BCE::Doubt mayrun(b, b.Weighing() && !runs);
    // Counted push loops `for _ in n { ...; a.push(x); ...; }`: when no other
    // statement can touch a's length and no break or continue skips an
    // iteration, the loop grows a by its push count per iteration, so
    // afterwards len(a) == len-before + k*n. A push also bumps every place
    // that may name its receiver's array (GrowShrinkKill), so pushes onto
    // two places that may be one array rule each other out. Where some
    // iterations push nothing (PushesOf), the length grows by at most that.
    vector<pair<int, int64_t>> pushpids;
    vector<BCE::Term> prelens;
    vector<pair<int, BCE::Term>> atmost;
    auto eachlen = each ? b.LenTermOf(iter) : BCE::Term {};
    auto pushes = b.PushedIn(body);
    if (!pushes.empty() && !body->tail && !b.HasIterationJumps(body)) {
        // Each counted push's receiver, named before any statement is
        // summarized, since a summary only reports places that exist.
        vector<int> pushed, upushed;
        for (auto st : body->stmts) {
            auto pid = -1;
            if (auto pc = Is<Call>(st); pc && pc->builtin == B_PUSH) {
                auto pan = pc->ArgNodes();
                pid = pan.size() == 2 ? b.PlaceOf(pan[0]) : -1;
            }
            auto upid = b.BoundArrPlace(pid);
            if (pid >= 0) {
                // The value pushed is evaluated first, and may itself change
                // the receiver's length or what the receiver names.
                set<int> argbumps;
                b.SummarizeInto(Is<Call>(st)->ArgNodes()[1], argbumps);
                if (argbumps.count(pid) || argbumps.count(upid)) pid = upid = -1;
            }
            pushed.push_back(pid);
            upushed.push_back(upid);
        }
        map<int, int64_t> counts;
        set<int> otherbumps;
        for (size_t i = 0; i < body->stmts.size(); i++) {
            set<int> bumps;
            b.SummarizeInto(body->stmts[i], bumps);
            if (pushed[i] >= 0) {
                counts[pushed[i]]++;
                bumps.erase(pushed[i]);
                if (upushed[i] >= 0) {
                    counts[upushed[i]]++;
                    bumps.erase(upushed[i]);
                }
            }
            otherbumps.insert(bumps.begin(), bumps.end());
        }
        for (auto &[pid, k] : counts)
            if (!otherbumps.count(pid)) {
                pushpids.push_back({ pid, k });
                prelens.push_back(BCE::Term { true, b.LenBase(pid), 0 });
            }
    }
    for (auto pid : pushes) {
        auto counted = any_of(pushpids.begin(), pushpids.end(),
                              [&](const pair<int, int64_t> &p) { return p.first == pid; });
        if (!counted && b.PushesOf(body, pid) <= 1)
            atmost.push_back({ pid, { true, b.LenBase(pid), 0 } });
    }
    // Growth during iteration is legal (§6.5), so the length is re-read every
    // iteration unless nothing in the body can change it -- which is what the
    // kill summary answers, calls included.
    auto iterpid = -1;
    if (b.mode == BCE::M_JUDGE && each) {
        iterpid = b.PlaceOf(iter);
        if (iterpid < 0) iterpid = b.ElemPlaceOf(iter);
    }
    auto iv = each ? idxdef : vdef;
    // A counter the body steps by at most one per iteration (StepsOf) keeps
    // the distance to the index it had on entry from growing: v <= start + c
    // there gives v <= i + c on every iteration, the `lt <= i` that the swap
    // index of a branchless partition needs. The index moves by exactly one
    // per iteration, as long as nothing but the loop can write it.
    struct Stepped { VarDef *v; int64_t c, least; };
    vector<Stepped> stepped;
    auto tied = iv && b.IntBaseVar(iv) && !iv->captured && !b.addrof.count(iv);
    if (!iv || tied) {
        auto start = each ? BCE::Term { true, BCE::Zero(), 0 } : lot;
        if (start.ok && b.CmpAdmissible(start))
            for (auto v : b.StepCounters(body)) {
                auto c = BCE::SatSub(b.Dist(b.VarBase(v), start.b), start.off);
                if (BCE::SmallOff(c)) stepped.push_back({ v, c, b.Dist(BCE::Zero(), b.VarBase(v)) });
            }
    }
    vector<pair<Node *, BCE::Base>> lanecands;
    set<VarDef *> laneinside;
    auto lanes = (par & PF_SIMD) && b.mode == BCE::M_JUDGE && !b.probing;
    if (lanes) {
        set<VarDef *> seen;
        b.LaneCandidates(iter, lanecands, seen, laneinside);
        b.LaneCandidates(body, lanecands, seen, laneinside);
    }
    b.loopdepth++;
    // Codegen reads the views ahead of the whole loop, the iteration
    // expression included, so what that expression changes counts too.
    auto lv = b.PrepLoopViews(body, iter);
    set<int> kills;
    b.StripKills(body, (iterpid >= 0 || !lv.Empty()) ? &kills : nullptr);
    if (iterpid >= 0) fixedlen = !kills.count(iterpid);
    if (b.mode == BCE::M_JUDGE) {
        if (!lv.Empty()) b.SummarizeInto(iter, kills);
        BCE::FinishLoopViews(lv, kills, hoistrefs, hoistfields);
    }
    if (each) {
        lot = BCE::Term { true, BCE::Zero(), 0 };
        hit = b.LenTermOf(iter);
        // With the body's kills stripped, what bounds the length now bounds
        // it wherever an iteration tests it.
        if (b.mode == BCE::M_JUDGE) {
            lenbound = -1;
            lenexact = false;
            auto up = hit.ok ? b.Dist(hit.b, BCE::Zero()) : BCE::INF;
            auto ub = up == BCE::INF ? BCE::INF : BCE::SatAdd(up, hit.off);
            if (ub >= 0 && ub < BCE::LENMAX) {
                lenbound = ub;
                lenexact = b.Query(BCE::Zero(), hit.b, BCE::SatSub(hit.off, ub));
            }
        }
    }
    // There are hit - lot iterations, or fewer where one breaks.
    auto counted = lot.ok && hit.ok && b.CmpAdmissible(hit) &&
                   (!each || (eachlen.ok && eachlen.b == hit.b && eachlen.off == hit.off)) &&
                   b.Query(lot.b, hit.b, BCE::SatSub(hit.off, lot.off));
    // So such a counter does not wrap, and stays above what it was above.
    if (counted) for (auto &s : stepped) {
        if (!BCE::SmallOff(s.least)) continue;
        auto last = BCE::SatSub(IntRange(s.v->type->intstorage).second, BCE::SatAdd(hit.off, s.c));
        if ((s.c <= 0 && s.v->type->intstorage == IS_I64) || b.Query(hit.b, BCE::Zero(), last))
            b.AddFactB(BCE::Zero(), b.VarBase(s.v), s.least);
    }
    auto exitf = b.flow;
    if (iv) {
        auto vb = b.VarBase(iv);
        if (lot.ok) b.AddFactB(lot.b, vb, BCE::SatSub(0, lot.off));
        if (hit.ok) b.AddFactB(vb, hit.b, BCE::SatSub(hit.off, 1));
        for (auto &s : stepped) b.AddFactB(b.VarBase(s.v), vb, s.c);
    } else if (lot.ok && hit.ok) {
        // An iteration runs where there is one.
        auto least = BCE::SatSub(BCE::SatSub(hit.off, lot.off), 1);
        if (!(lot.b == hit.b)) b.AddFactB(lot.b, hit.b, least);
        else if (least < 0) b.Never();
    }
    if ((iterkind == IK_RANGE || iterkind == IK_COUNT) && idxdef)
        b.AddFactB(BCE::Zero(), b.VarBase(idxdef), 0);
    if (lanes) b.OpenLanes(this, lanecands, laneinside, iv);
    b.Walk(body);
    if (lanes) b.lanerecs.pop_back();
    b.JudgeLoop(this);
    b.flow = std::move(exitf);
    b.loopdepth--;
    if (counted) for (auto &s : stepped)
        b.AddFactB(b.VarBase(s.v), hit.b, BCE::SatAdd(hit.off, s.c));
    if ((!pushpids.empty() || !atmost.empty()) && (!each || counted)) {
        BCE::Term iters;
        if (iterkind == IK_COUNT || each) {
            iters = hit;
        } else if (lot.ok && hit.ok) {
            if (lot.b == hit.b)
                iters = BCE::Term { true, BCE::Zero(), BCE::SatSub(hit.off, lot.off) };
            else if (lot.b.kind == BCE::BK_ZERO)
                iters = BCE::Term { true, hit.b, BCE::SatSub(hit.off, lot.off) };
        }
        // A negative count runs zero iterations; facts only when it is >= 0.
        if (iters.ok && b.CmpAdmissible(iters) &&
            b.Query(BCE::Zero(), iters.b, iters.off)) {
            for (size_t i = 0; i < pushpids.size(); i++) {
                auto [pid, k] = pushpids[i];
                auto &pre = prelens[i];
                auto post = b.LenBase(pid);
                if (iters.b.kind == BCE::BK_ZERO) {
                    auto total = iters.off;
                    for (auto m = int64_t(1); m < k && total != BCE::INF; m++)
                        total = BCE::SatAdd(total, iters.off);
                    if (total == BCE::INF) continue;
                    b.AddFactB(post, pre.b, total);              // post == pre + k*n.
                    b.AddFactB(pre.b, post, BCE::SatSub(0, total));
                } else if (k == 1) {
                    b.AddFactB(iters.b, post, BCE::SatSub(0, iters.off));   // n <= post.
                    if (b.Query(pre.b, BCE::Zero(), 0))                     // pre == 0:
                        b.AddFactB(post, iters.b, iters.off);               // post == n.
                }
            }
            for (auto &[pid, pre] : atmost) {
                if (iters.b.kind == BCE::BK_ZERO) b.AddFactB(b.LenBase(pid), pre.b, iters.off);
                else if (b.Query(pre.b, BCE::Zero(), 0)) b.AddFactB(b.LenBase(pid), iters.b, iters.off);
            }
        }
    }
    return true;
}

inline bool InlineBlock::BceWalk(BCE &b) {
    if (b.mode == BCE::M_KILLS) {
        b.Walk(body);
        return true;
    }
    b.inlined.push_back(this);
    // A trailing return to this block is its one normal exit and needs no
    // havoc; earlier ones join the end from other states.
    auto &stmts = body->stmts;
    Node *last = stmts.empty() ? nullptr : stmts.back();
    auto lastret = Is<Return>(last) && ((Return *)last)->target == sf;
    auto early = false;
    for (size_t i = 0; i + 1 < stmts.size(); i++)
        early = early || ReturnsTo(stmts[i], sf);
    if (last) {
        if (lastret) {
            for (auto v : ((Return *)last)->vals)
                early = early || ReturnsTo(v, sf);
        } else {
            early = early || ReturnsTo(last, sf);
        }
    }
    if (body->tail) early = early || ReturnsTo(body->tail, sf);
    if (!early) {
        b.Walk(body);
    } else {
        auto entry = b.flow;
        b.Walk(body);
        b.flow = std::move(entry);
        b.StripKills(body);
    }
    b.inlined.pop_back();
    return true;
}

inline bool Return::BceWalk(BCE &b) {
    if (finishes) {
        for (auto s : stores) b.Walk(s);
        return false;
    }
    auto judged = b.mode == BCE::M_REFUTE && !b.judging->promises.empty() &&
                  target == b.judging->sf;
    if (judged && vals.size() == 1) b.NoteYields(vals[0]);
    vector<BCE::Yielded> results;
    for (auto v : vals) {
        b.Walk(v);
        if (judged) results.push_back(b.YieldedTerm(results.size(), v));
    }
    if (judged && vals.size() != 1) b.JudgeReturn(this, results);
    return false;
}

inline bool Break::BceWalk(BCE &b) {
    b.Walk(val);
    return false;
}

inline bool Continue::BceWalk(BCE &) { return false; }

inline bool Yield::BceWalk(BCE &b) {
    b.Walk(val);
    for (auto &k : kept) b.Walk(k.store);
    b.KillSuspension();
    b.mayhaveleft = true;   // Nothing need resume it.
    return true;
}

// A deferred body runs at every exit of its block, not where it is written
// (§6.6). Its checks are judged without the facts that hold here, since a
// write between here and an exit may have undone them, and what it kills is
// killed from here on, which covers the exits inside the block, and once
// more at the block's end for the facts stated after it (Block::BceWalk). A
// loop or `block` left by a break strips its whole body's kills after it,
// this body's among them, and a loop's entry strips its body's, which a
// continue returns to.
inline bool Defer::BceWalk(BCE &b) {
    if (b.mode != BCE::M_KILLS) {
        auto saved = b.Afresh();
        b.loopdepth++;
        BCE::Doubt mayrun(b, true);   // Not where the program ends first.
        b.Walk(body);
        b.loopdepth--;
        b.flow = std::move(saved);
        b.deferred.push_back(this);
    }
    b.StripKills(body);
    return true;
}

inline bool VarDecl::BceWalk(BCE &b) {
    if (b.InInlineArg(this)) {
        auto ib = b.inlined.back();
        b.inlined.pop_back();
        for (auto i : inits) b.Walk(i);
        b.inlined.push_back(ib);
    } else {
        for (auto i : inits) b.Walk(i);
    }
    if (defs.size() == 1 && inits.size() == 1 && defs[0]) {
        auto v = defs[0];
        if (b.mode == BCE::M_REFUTE) b.NoteFixedCond(v, inits[0]);
        auto lt = b.mode != BCE::M_KILLS ? b.FreshLenOf(inits[0]) : BCE::Term {};
        // A slice binding takes the length its bounds just stated; a slice
        // or reference bound to a place, that place's.
        if (b.mode != BCE::M_KILLS && v->type && v->type->kind == TY_SLICE &&
            Is<SliceExpr>(inits[0]))
            lt = b.slicelen;
        else if (b.mode != BCE::M_KILLS && !lt.ok && v->type && BCE::HasLen(v->type))
            lt = b.BoundLenOf(inits[0]);
        if (b.IntBaseVar(v)) {
            b.SetWrite(v, inits[0], true);
        } else if (b.FullU64(v)) {
            b.WriteFullU64(v, inits[0]);
        } else if (b.loopdepth > 0 && v->type && IsRefOrSlice(v->type)) {
            b.RebindKill(v);   // Loop-repeated redeclaration rebinds.
        } else if (b.loopdepth > 0 && v->type && v->type->kind != TY_FLT &&
                   v->type->kind != TY_BOOL && v->type->kind != TY_INT) {
            b.StorageWriteKill(BCE::UK_OWNED, v, v);   // Loop-repeated reconstruction.
        }
        if (lt.ok) {
            auto pid = b.PlaceOfVar(v);
            if (pid >= 0) b.ExactLenIs(pid, lt);
        }
        if (b.mode != BCE::M_KILLS) b.CopiedLens(v, inits[0]);
        // A slice of a whole limited array is no longer than its capacity.
        if (b.mode != BCE::M_KILLS && v->type && v->type->kind == TY_SLICE) {
            auto cap = BCE::DeclCap(inits[0]);
            auto pid = cap >= 0 ? b.PlaceOfVar(v) : -1;
            if (pid >= 0) b.AddFactB(b.LenBase(pid), BCE::Zero(), cap);
        }
    } else {
        auto c = inits.size() == 1 ? Is<Call>(inits[0]) : nullptr;
        vector<BCE::Term> terms;
        for (size_t i = 0; c && i < defs.size(); i++) terms.push_back(b.CallResult(c, i));
        for (size_t i = 0; i < defs.size(); i++) {
            auto d = defs[i];
            if (!d) continue;
            b.VarKillWrite(d);
            if (c && terms[i].ok) b.TakesResult(d, terms[i]);
        }
    }
    return true;
}

inline bool Assign::BceWalk(BCE &b) {
    b.WalkLvalParts(lval);
    auto gen = b.nextgen;
    b.Walk(rhs);
    if (op == T_DIVEQ || op == T_MODEQ) {
        b.RefuteDivision(this, op, rhs);
        auto t = lval->exprtype;
        if (pointee && t && t->kind == TY_REF) t = t->ref->sub;
        if (b.mode == BCE::M_JUDGE && b.nextgen == gen && t && t->kind == TY_INT &&
            t->intstorage != IS_VARINT) safediv = b.SafeDivision(this, op, t, lval, rhs);
    }
    if (op == T_DOTASSIGN) {
        auto ch = b.ChainOf(lval);
        if (Is<Ident>(lval) && ch.kind == BCE::CH_OK) {
            // Only the places rooted at a reference variable read it.
            b.RebindKill(ch.root);
            // A reference variable rebound to a place has that place's length.
            if (b.mode != BCE::M_KILLS) {
                auto lt = b.BoundLenOf(rhs);
                auto pid = lt.ok ? b.PlaceOfVar(ch.root) : -1;
                if (pid >= 0) b.ExactLenIs(pid, lt);
            }
            return true;
        }
        // A field or element slot lies in storage that other names may reach
        // too (`p.r` is `h.r` where `p = &h`). The kill reports that storage
        // in the summary even where no place tracks it.
        auto [k, u] = b.ChainUlt(lval, true);
        b.RefSlotWriteKill(k, u, ch.root);
        return true;
    }
    if (pointee) {
        auto pt = lval->exprtype;
        b.PointeeWriteKill(lval, pt && pt->kind == TY_REF ? pt->ref->sub : nullptr);
        return true;
    }
    if (auto id = Is<Ident>(lval)) {
        auto v = id->vdef;
        if (!v) return true;
        if (b.IntBaseVar(v)) {
            if (op == T_ASSIGN) {
                b.SetWrite(v, rhs, false);
            } else if (op == T_PLUSEQ || op == T_MINUSEQ) {
                auto lit = Is<IntLit>(rhs);
                if (lit && !lit->uns && BCE::SmallOff(lit->val))
                    b.ShiftWrite(v, op == T_PLUSEQ ? lit->val : -lit->val);
                else if (BCE::IsUnitStep(this, v)) b.StepWrite(v);
                // As `v = v + rhs`, unless the rhs changed what v + rhs
                // would read (Binary::BceWalk's effectful terms).
                else b.SetWrite(v, b.nextgen == gen ? b.CompoundSum(this) : nullptr, false);
            } else if (BCE::CompoundOp(op) != T_ASSIGN && !BCE::WritesVar(rhs, v)) {
                // As `v = v op rhs`, on the same condition.
                b.SetWrite(v, b.nextgen == gen ? b.CompoundSum(this) : nullptr, false);
            } else {
                b.VarKillWrite(v);
            }
            return true;
        }
        if (b.FullU64(v)) {
            b.WriteFullU64(v, op == T_ASSIGN ? rhs : nullptr);
            return true;
        }
        auto t = v->type;
        auto fresh = b.mode != BCE::M_KILLS && t && t->kind == TY_ARRAY && op == T_ASSIGN
                         ? b.FreshLenOf(rhs) : BCE::Term {};
        if (b.mode != BCE::M_KILLS && t && t->kind == TY_SLICE && op == T_ASSIGN)
            fresh = Is<SliceExpr>(rhs) ? b.slicelen : b.BoundLenOf(rhs);
        // A slice variable is the slot that references to it measure too.
        if (t && t->kind == TY_SLICE) b.SlotWriteKill(BCE::UK_OWNED, v);
        else if (t && t->kind != TY_FLT && t->kind != TY_BOOL && t->kind != TY_INT)
            b.StorageWriteKill(BCE::UK_OWNED, v, v);
        if (fresh.ok) {
            auto pid = b.PlaceOfVar(v);
            if (pid >= 0) b.ExactLenIs(pid, fresh);
        }
        return true;
    }
    b.CompoundLvalWriteKill(lval);
    return true;
}

inline bool IncDec::BceWalk(BCE &b) {
    b.WalkLvalParts(lval);
    auto lt = lval->exprtype;
    if (lt && lt->kind == TY_REF) {
        b.PointeeWriteKill(lval, lt->ref->sub);
        return true;
    }
    if (auto id = Is<Ident>(lval); id && id->vdef) {
        if (b.IntBaseVar(id->vdef)) b.ShiftWrite(id->vdef, op == T_INC ? 1 : -1);
        else b.VarKillWrite(id->vdef);
    }
    // A field or element integer is not a tracked base.
    return true;
}

}  // namespace goose
