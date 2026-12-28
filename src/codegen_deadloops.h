// Goose compiler — the loops MSVC needs kept apart (DeadLoops). All of this is
// for one bug of its optimizer.
//
// C compiler bug workaround [msvc-dead-loop-guard] (test/cc_bugs/README.md):
// cl up to 19.51 stops with an internal error on two loops in a row that run
// the same number of times, where nothing uses what the first one computes.
// GS_MSVC_BUG_LOOP_END (runtime.h) between them avoids it. Anywhere else it
// can make cl lay out a hot function worse, so it goes only where two such
// loops may come to stand next to each other, which this finds in the checked
// program. Which results go unused is not known here: cl sees that after
// inlining.
//
// DO NOT take a place away because the macro looks useless there: it does
// nothing for the program, and a missing one is a program that no longer
// compiles under cl 19.28 to 19.51. test/codegen/dead_loop_pairs.goose has a
// pair for each way two loops meet that this follows.
#pragma once

namespace goose {

// Walks each function's body once in the order it runs, with the counted loops
// that may have ended just before. Whatever leaves a trace in the C between two
// loops keeps them apart: a write to an element or a global, a growth, a print,
// another loop. That holds only for what runs whatever a condition says, since
// a condition can be a constant once cl has inlined the function.
struct DeadLoops {
    // How often a loop runs, as far as it can be told: a constant number of
    // times, or some other number, which can turn out to be any.
    struct Count {
        bool known = false;
        uint64_t n = 0;
        bool operator==(const Count &o) const { return known == o.known && n == o.n; }
        bool MayBe(const Count &o) const { return !known || !o.known || n == o.n; }
    };
    // A loop that may have ended just before: what GS_MSVC_BUG_LOOP_END goes
    // behind, the loop's body or the statement that calls the function it is
    // in. The walk of a function or loop body starts with a mark, which stands
    // for what ran before that body.
    struct Ended {
        const Node *at;
        Count count;
        bool mark = false;
        bool operator==(const Ended &o) const {
            return at == o.at && count == o.count && mark == o.mark;
        }
    };
    using Before = vector<Ended>;

    // What a call of a function can do to the loops around the call.
    struct Summary {
        bool passes = true;     // It may leave no trace at all.
        vector<Count> first;    // The loops it may start with.
        vector<Count> last;     // The loops it may end with.
    };

    unordered_set<const Node *> apart;   // Where GS_MSVC_BUG_LOOP_END goes (Ended::at).
    unordered_map<const FnSpec *, Summary> summaries;

    static constexpr int MAXDEPTH = 64;
    int depth = 0;

    // The function being walked.
    Summary *sum = nullptr;
    const Node *fnbody = nullptr;
    Before before;
    Before jumped;                   // At the jumps to the end of a construct around.
    Before next;                     // At the jumps to a loop's next iteration.
    Before returned;                 // At the function's returns.
    // The defers of the blocks being walked, and how many of them were there
    // around what a `break` leaves, around the loop a `continue` goes on with,
    // and around each inlined function.
    vector<Defer *> defers;
    size_t breakdefers = 0, nextdefers = 0;
    vector<pair<const SFunction *, size_t>> inlined;
    const Node *stmt = nullptr;

    template<typename T> static void Add(vector<T> &to, const vector<T> &from) {
        for (auto &e : from) if (find(to.begin(), to.end(), e) == to.end()) to.push_back(e);
    }

    static bool HasMark(const Before &b, const Node *body) {
        return any_of(b.begin(), b.end(), [&](auto &e) { return e.mark && e.at == body; });
    }

    const Summary &Of(const FnSpec *sp) {
        // Deeper in calls than cl inlines, and than this recurses.
        static const Summary unknown { true, { {} }, { {} } };
        if (depth > MAXDEPTH) return unknown;
        auto [it, isnew] = summaries.emplace(sp, Summary {});
        // The call of a recursion finds the summary as it starts out: cl does
        // not inline it without end.
        if (!isnew || !sp->body) return it->second;
        DeadLoops w;
        w.apart.swap(apart);
        w.summaries.swap(summaries);
        Summary s;
        w.sum = &s;
        w.fnbody = sp->body;
        w.depth = depth + 1;
        w.before = { { sp->body, {}, true } };
        w.Walk(sp->body);
        Add(w.before, w.returned);
        s.passes = HasMark(w.before, sp->body);
        for (auto &e : w.before) if (!e.mark) Add(s.last, { e.count });
        apart.swap(w.apart);
        summaries.swap(w.summaries);
        return summaries[sp] = s;
    }

    void Called(const FnSpec *sp, const Before &was) {
        if (!sp) return;
        if (sp->sf->isextern) {
            if (sp->sf->ispure) Add(before, was);
            return;
        }
        auto s = Of(sp);
        for (auto &c : s.first) Starts(c, was);
        if (s.passes) Add(before, was);
        for (auto &c : s.last) Add(before, { { stmt, c } });
    }

    // A loop starts after what is in `was`. The first of an iteration is the
    // first of no function, and is in a loop, which needs no keeping apart.
    void Starts(const Count &count, const Before &was) {
        for (auto &e : was) {
            if (!e.mark) {
                if (e.count.MayBe(count)) apart.insert(e.at);
            } else if (e.at == fnbody) {
                Add(sum->first, { count });
            }
        }
    }

    // Walks the defers that leaving the blocks inside `outer` of them runs.
    void RunDefers(size_t outer) {
        auto all = defers;
        while (defers.size() > outer) {
            auto body = defers.back()->body;
            defers.pop_back();
            Walk(body);
        }
        defers = std::move(all);
    }

    // Walks a construct that jumps in it can lead to the end of.
    template<typename F> void Construct(F walk) {
        Before outer;
        outer.swap(jumped);
        walk();
        Add(before, jumped);
        Add(jumped, outer);
    }

    static bool Steps(Node *n, const VarDef *v) {
        if (!n) return false;
        auto is = [&](Node *lv) { auto id = Is<Ident>(lv); return id && id->vdef == v; };
        if (auto inc = Is<IncDec>(n); inc && inc->op == T_INC && is(inc->lval)) return true;
        if (auto a = Is<Assign>(n); a && (a->op == T_PLUSEQ || a->op == T_ASSIGN) && is(a->lval))
            return true;
        auto found = false;
        RunChildren(n, [&](Node *ch) { found = found || Steps(ch, v); });
        return found;
    }

    // Whether a loop's condition counts a variable up that its body steps.
    static bool CountsUp(Node *cond, Node *body) {
        auto b = Is<Binary>(cond);
        if (!b) return false;
        if (b->op == T_ANDAND) return CountsUp(b->left, body) || CountsUp(b->right, body);
        if (b->op != T_LT && b->op != T_LTEQ && b->op != T_GT && b->op != T_GTEQ && b->op != T_NEQ)
            return false;
        for (auto side : { b->left, b->right }) {
            auto id = Is<Ident>(side);
            if (id && id->vdef && id->vdef->type && id->vdef->type->kind == TY_INT &&
                Steps(body, id->vdef))
                return true;
        }
        return false;
    }

    static Count CountOf(ForLoop *f) {
        auto lit = [](Node *n, int64_t &v) {
            if (auto i = Is<IntLit>(n); i && !i->uns) return v = i->val, true;
            auto id = Is<Ident>(n);
            if (!id || !id->vdef || !id->vdef->constlit || id->vdef->constuns) return false;
            return v = id->vdef->constval, true;
        };
        int64_t lo = 0, hi = 0;
        if (auto r = Is<RangeExpr>(f->iter)) {
            if (lit(r->lo, lo) && lit(r->hi, hi))
                return { true, hi > lo ? (uint64_t)hi - (uint64_t)lo : 0 };
        } else if (lit(f->iter, hi)) {
            return { true, hi > 0 ? (uint64_t)hi : 0 };
        }
        return {};
    }

    // Walks a loop's body. The loop is one of two that may have to be kept
    // apart where it is `counted` and an iteration may leave no trace: where
    // what ran before the iteration can be what ran last at its end.
    void Loop(Node *body, bool counted, const Count &count) {
        auto was = std::move(before);
        Before outerjumped, outernext;
        outerjumped.swap(jumped);
        outernext.swap(next);
        before = { { body, {}, true } };
        auto outerbreak = breakdefers, outernextdefers = nextdefers;
        breakdefers = nextdefers = defers.size();
        Walk(body);
        breakdefers = outerbreak;
        nextdefers = outernextdefers;
        auto traceless = HasMark(before, body) || HasMark(next, body);
        auto own = [&](auto &e) { return e.mark && e.at == body; };
        jumped.erase(remove_if(jumped.begin(), jumped.end(), own), jumped.end());
        before = jumped;
        Add(jumped, outerjumped);
        next = std::move(outernext);
        if (!counted || !traceless) return;
        Starts(count, was);
        Add(before, { { body, count } });
    }

    void WalkArms(const vector<Node *> &arms) {
        auto was = before;
        Before after;
        for (auto a : arms) {
            before = was;
            Walk(a);
            Add(after, before);
        }
        before = after;
    }

    void Walk(Node *n) {
        if (!n || Is<FunVal>(n) || Is<FnDecl>(n)) return;
        if (auto b = Is<Block>(n)) {
            auto outer = stmt;
            auto outerdefers = defers.size();
            for (auto st : b->stmts) {
                stmt = st;
                if (auto d = Is<Defer>(st)) defers.push_back(d);
                else Walk(st);
            }
            // A tail is a statement where it gives no value.
            auto isstmt = b->tail && (!b->tail->exprtype || b->tail->exprtype->kind == TY_VOID);
            stmt = isstmt ? b->tail : outer;
            Walk(b->tail);
            stmt = outer;
            RunDefers(outerdefers);
            defers.resize(outerdefers);
            return;
        }
        if (auto f = Is<ForLoop>(n)) {
            Walk(f->iter);
            return Loop(f->body, !f->Outlined() && !f->backwards && !f->suspends, CountOf(f));
        }
        if (auto w = Is<While>(n)) {
            Walk(w->cond);
            return Loop(w->body, w->countdown || CountsUp(w->cond, w->body), {});
        }
        if (auto l = Is<LoopExpr>(n)) return Loop(l->body, true, {});
        if (auto ie = Is<IfExpr>(n)) {
            Walk(ie->cond);
            return WalkArms({ ie->thenb, ie->elseb });
        }
        if (auto m = Is<MatchExpr>(n)) {
            Walk(m->scrutinee);
            vector<Node *> arms;
            for (auto &a : m->arms) arms.push_back(a.body);
            return WalkArms(arms);
        }
        if (auto b = Is<Binary>(n); b && (b->op == T_ANDAND || b->op == T_OROR)) {
            Walk(b->left);
            return WalkArms({ b->right, nullptr });
        }
        if (auto e = Is<EarlyBlock>(n)) {
            auto outerdefers = breakdefers;
            breakdefers = defers.size();
            Construct([&]() { Walk(e->body); });
            breakdefers = outerdefers;
            return;
        }
        if (auto ib = Is<InlineBlock>(n)) {
            inlined.push_back({ ib->sf, defers.size() });
            Construct([&]() { Walk(ib->body); });
            inlined.pop_back();
            return;
        }
        RunChildren(n, [&](Node *ch) { Walk(ch); });
        if (Is<Break>(n) || Is<Continue>(n)) {
            RunDefers(Is<Break>(n) ? breakdefers : nextdefers);
            Add(Is<Break>(n) ? jumped : next, before);
            before.clear();
        } else if (auto r = Is<Return>(n)) {
            auto to = find_if(inlined.rbegin(), inlined.rend(),
                              [&](auto &i) { return i.first == r->target; });
            // A defer may itself contain an inlined call, invalidating `to`.
            auto local = to != inlined.rend();
            RunDefers(local ? to->second : 0);
            Add(local ? jumped : returned, before);
            before.clear();
        } else if (Is<Yield>(n)) {
            before.clear();
        } else if (auto c = Is<Call>(n)) {
            WalkCall(c);
        } else if (Is<Assign>(n) || Is<IncDec>(n)) {
            auto lv = Is<Assign>(n) ? Is<Assign>(n)->lval : Is<IncDec>(n)->lval;
            while (auto d = Is<Dot>(lv)) lv = d->obj;
            auto id = Is<Ident>(lv);
            if (Is<Index>(lv) || (id && id->vdef && id->vdef->isglobal)) before.clear();
        }
    }

    void WalkCall(Call *c) {
        if (c->builtin >= 0) {
            auto &def = BuiltinByKind(c->builtin);
            if (c->builtin == B_PRINT || *def.grows || (def.flags & (BF_WRITE | BF_OUTARG)))
                before.clear();
        } else if (c->spec || !c->dispatch.empty()) {
            auto was = std::move(before);
            before.clear();
            Called(c->spec, was);
            for (auto sp : c->dispatch) Called(sp, was);
        }
    }
};

}  // namespace goose
