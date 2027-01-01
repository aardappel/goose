// Goose compiler — the typechecker. Whole-program, call-graph order (§10.1):
// starting from global initializers and main, every function is checked per
// unique specialization of (argument types, reference roots and writability,
// bound function values), with generic parameters substituted (§7.7, §10.2).
// Each specialization gets a clone of the function body with all annotations
// (types, resolved symbols) filled in; those clones are what later phases
// (optimization/codegen) consume.
//
// References are transparent (§3.8): an expression denoting a reference
// behaves as its pointee in every value context (the checker "decays" it),
// except where the destination type is itself a reference — initialization,
// reference-typed parameters/fields, `.=` — which binds the reference value.
// Plain `=` through a reference writes the pointee; `.=` rebinds it.
//
// The lifetime system (§9) is implemented as: every reference/slice-typed
// value carries every place it may point (Roots, ast.h): one alternative
// per root, a VarDef (null = static data) with a bit saying whether that
// root owns the pointee or merely outlives it, and the provenance bits
// (writable §9.5, reusable §5.4). A value that may be any of several -- an
// if's branches, a variable's bindings, a call's returns -- has all of
// their alternatives, and every rule asks each of them. Roots are compared
// by scope depth along the current compile-time call path; only rules that
// need the pointee's *identity* -- storing it as a relative reference
// (§3.9), and codegen's proof that two fat reference parameters are
// distinct stacks -- need a single exact alternative, and fall back to the
// conservative path without one. A reference read out of a container is
// re-rooted by ReadBackRoot: the container bounds the lifetime, and the
// candidate variables of the enclosing scope that can hold the pointee by
// value are its alternatives, exact where one is a variable's own storage
// (§9.5). Other deliberate v1 rules (now part of the spec, §9.2/§9.5): a
// read-back reference is writable regardless of its original provenance
// (writability launders through storage -- the language's const-cast
// loophole); a reference variable commits to one root depth for its whole
// life. A function's result is rooted as a branch value is: each call maps
// the roots its returns give to its own arguments.
// Inside a recursive cycle (§7.8) a reference may be stored
// only if it is rooted at a global, at a local of an enclosing function
// outside the cycle, at a pool parameter -- a parameter root class whose
// members are all references to resizable-class values, which no cycle
// function holds across a call into its cycle (VarDef::poolclass,
// JoinCycle), and which a back edge must then pass exactly as the entry call
// did (ValidatePoolArgs) -- or at a threaded parameter: a class of exactly
// rooted references or slices that every call into the cycle passes on as
// it was first given, from storage outside every cycle, or gives storage
// outside the cycle that outlives it, such as what it reads out of a free
// variable (ThreadedClass, bounded). A back edge may pass a threaded class
// something else, so a store relies on it, and that call is then an error
// at the store (ValidateThreadArgs). A cycle's *return* roots, shrinks,
// growths, stores and rebinds cannot come
// from its bodies' records while a back edge reaches a function before its
// body is checked through, so a cycle is checked in rounds: the first with
// back edges that have no effects and results pointing nowhere yet, each
// later one reading what the round before recorded, until nothing recorded
// changes (CheckSpecBody). Remaining conservatisms marked TODO: long-distance
// returns carry only global/static refs, and references rooted at a caller's
// fixed-size local that a call back into the cycle replaces are still
// pass-down-only inside a cycle.
//
// This file holds the TypeCheck class -- its state, the small utilities, and
// the driver -- with its members declared in the order they are defined
// across typecheck_types.h, typecheck_exprs.h, typecheck_flow.h,
// typecheck_calls.h and typecheck_builtins.h; the per-node Check overrides
// are typecheck_nodes.h.
#pragma once

#include <climits>

#include "type_queries.h"

namespace goose {

enum IterKind { IK_RANGE, IK_COUNT, IK_ARRAY, IK_SLICE };

// Type validation positions: what may be declared where.
enum ValidPos { VT_LOCAL, VT_GLOBAL, VT_PARAM, VT_RET, VT_FIELD, VT_ELEM, VT_POINTEE };

// Whether a `break` in a loop's body gives the loop a value: one no construct
// inside the body is the target of instead (FindBreakScope) -- a nested
// loop, a `block` or a function value. A `for`'s iterated expression runs
// before its loop does.
inline bool BreaksWithValue(Node *body) {
    auto found = false;
    function<void(Node *)> walk = [&](Node *n) {
        if (found) return;
        if (auto b = Is<Break>(n); b && b->val) {
            found = true;
            return;
        }
        if (auto f = Is<ForLoop>(n)) {
            walk(f->iter);
            return;
        }
        if (Is<LoopExpr>(n) || Is<While>(n) || Is<EarlyBlock>(n) || Is<FunVal>(n)) return;
        n->Children(walk);
    };
    walk(body);
    return found;
}

// A control construct, whose value is what one of its branches gives (§6.4).
inline bool IsBranchConstruct(const Node *n) {
    return Is<IfExpr>(n) || Is<MatchExpr>(n) || Is<Block>(n) || Is<EarlyBlock>(n) ||
           Is<LoopExpr>(n);
}

struct TypeCheck {
    Ast &ast;
    StableTypeGraph stabletypes;
    unordered_map<const void *, vector<TypeExpr *>> arrayelements;
    // CanContain's and ReachesThroughRefs' answers for complete type graphs:
    // RootCandidates asks them of every variable in scope and every global,
    // at each store and shrink it judges.
    using TypePairCache = flat_map<pair<TypeExpr *, TypeExpr *>, bool>;
    TypePairCache cancontain, reachesthrough;
    // ReachedThroughRefs' answers for complete type graphs, which the shrink
    // checks (CanHoldViewInto, HeldViews) ask of the same few types for
    // every holder in scope at every shrink they judge.
    unordered_map<TypeExpr *, vector<TypeExpr *>> reachedthrough;
    // HoldsPlainRef's answers for complete type graphs: shrink scans ask it of
    // every variable in scope on every shrink, and a nested value-struct DAG
    // otherwise walks shared field types repeatedly.
    flat_map<TypeExpr *, bool> holdsplainref;
    // The globals RootCandidates has to ask about for a pointee of each type,
    // once every one is checked: those whose storage can hold it, and those
    // it may be reached through. In declaration order.
    flat_map<TypeExpr *, vector<pair<VarDecl *, VarDef *>>> globalcands;
    bool library = false;   // Built for a C host (--header): fn main() is optional.
    bool nomain = false;    // Checking only: a file without fn main() is checked on its own.

    // (Val, the checked value of an expression, lives in ast.h: node Check
    // overrides return it.)

    // What a temporary holds (TempContents): where its contents point, and
    // the container whose store events describe them exactly, if any.
    struct ReadBack {
        Roots roots;
        VarDef *from = nullptr;
    };

    // An assignable/addressable path: Ident, field, or element. Its
    // provenance names the storage's owner, and `writable` whether the whole
    // path admits writes.
    struct LVal : Prov {
        TypeExpr *type = nullptr;    // The location's own type (varints undecoded).
        VarDef *var = nullptr;       // Set when the path is a bare variable name.
        // The location is a `let` binding or field itself, which is not
        // assigned as a whole (§4.4); its contents are another matter.
        bool letbound = false;
        string_view letname;
        VarDef *copyof = nullptr;    // The path starts at a by-value binding (VarDef::copybind).
        bool fromstorage = false;    // Reached by a field or element step, so a
                                     // reference read out of it is a read-back (§9.5).
        bool throughref = false;     // Reached by crossing a reference: a slice
                                     // loaded out of it is the slot's (SlotView).
        // The location itself is a field or an element, not the pointee of
        // a reference, which may be a variable: what is loaded out of it
        // was stored there (Prov::slotread).
        bool isslot = false;
        bool fotail = false;         // A frame object's resizable tail: has its own header (C.2).
        bool isvarint = false;       // varint field: read-only refs, not assignable.
        // A path into a temporary that has not crossed a reference: a
        // reference or slice loaded out of it points where the temporary's
        // holder root says (TempContents), not into the temporary.
        bool intemp = false;
        ReadBack contents;
        VarDef *basevar = nullptr;   // As Val::basevar.
        VarDef *parcapt = nullptr;   // As Val::parcapt, Val::parwritable (§11.3).
        bool parwritable = false;
        // The marked loops around the innermost whose index a step of this
        // path was at: an iteration of each owns what the path has reached
        // (ParBody::Owned::outer).
        uint32_t parouter = 0;
        // A step of this path indexed a captured array at something other
        // than a marked loop's index: what lies beyond is any element's, so
        // the mention of the variable stays a free use whatever a later step
        // is at.
        bool parplain = false;
        // The mention of the captured variable this path starts at, while
        // the path has only stepped into fields from it (ParBody::useroots).
        Node *paruse = nullptr;
    };

    // What a nested function's body can name outside its own scopes (§7.5),
    // as its declaration sees it: the variables in scope there, innermost
    // first, and every function declared in the blocks around the
    // declaration, before or after it, then those the declaring body sees
    // from outside, each with the environment it is declared in.
    // A nested function a body can call, with the environment it is
    // declared in, the scope declaring it (its Scope::serial) and its place
    // among that scope's declarations: those of one name in one scope are
    // one overload set (§7.5).
    struct OuterFn {
        SFunction *sf = nullptr;
        FnSpec *env = nullptr;
        int scopeserial = 0;
        int order = 0;
    };
    struct DeclSite {
        vector<VarDef *> vars;
        vector<OuterFn> fns;
    };

    // A function body's exits as its caller's flow sees them (§4.4): the
    // variables outside it that it can name and were unassigned when its
    // check began -- the ones it may assign -- whether each is assigned at
    // every exit reached so far and may be at any of them (NoteExit), and
    // whether it may have been when the check began.
    struct BodyExits {
        vector<VarDef *> vars;
        vector<bool> assigned, maybeassigned, maybeonentry;
        bool reached = false;
        // The variables outside it that carry an obligation, and the join of
        // what its exits left of each (NoteExit).
        vector<VarDef *> linearvars;
        vector<LinearFlow> lin;
    };

    // One level of the compile-time call path.
    struct Frame {
        SFunction *sf = nullptr;     // Null for the global-initializer frame.
        FnSpec *spec = nullptr;      // Owner of locals declared here (null at globals).
        FnSpec *lexspec = nullptr;   // Lexical env: generic bindings, parent of nested fns.
        int lexframe = -1;           // Frame index for free-variable lookup chains.
        // A nested function's declaration site, which its body names things
        // through instead of the lexical parent frame's scopes as they are now.
        DeclSite *decl = nullptr;
        int scopebase = 0;           // First scope index belonging to this frame.
        int varbase = 0;             // First var index belonging to this frame.
        Line callline;               // Call site, for instantiation chain diagnostics.
        string_view expansiontrace;  // Structural entry containing the call site.
        bool isfunval = false;
        bool isdefault = false;    // Lexically isolated, but caller values remain live.
        // A function value's body checking its tail as its value, the value
        // of the call (CheckFunValCall, BuiltInPlace).
        bool tailvalue = false;
        // A parameter default's (§7.1): the function, which parameter, and
        // for a nested function its declaration site, whose names the
        // default may not use (DefaultScopeName).
        SFunction *defaultfn = nullptr;
        int defaultparam = -1;
        DeclSite *defaultsite = nullptr;
        // A field default's (§3.2): the declaration's field, and the literal
        // taking it, which builds a `defaultowner` (LitTypeStr).
        const Field *defaultfield = nullptr;
        const StructLit *defaultlit = nullptr;
        TypeExpr *defaultowner = nullptr;
        // Calls into a recursive cycle this frame has been inside so far, and
        // where it made the latest (JoinCycle).
        int cyclecalls = 0;
        Line cyclecall;
        // Its non-fixed-size locals in scope, or being initialized, at one of
        // those calls, each with the error it is unless the function returns
        // it (ResultLocals).
        struct HeldLocal { VarDef *v; Line at; string error; };
        vector<HeldLocal> heldlocals;
        // The body state its statements are checked in (StateOf): the
        // index in outerbodies the state is saved at while a body is
        // checked inside it, or past them for the state being checked now.
        int bodyidx = 0;
        // A specialization's body being checked (CheckSpecBodyOnce): its exits,
        // and the call it is checked for and its arguments, as the caller
        // checked them, where there is one.
        BodyExits *exits = nullptr;
        vector<Val> *argvals = nullptr;
        Call *call = nullptr;
    };

    enum ScopeKind { SK_PLAIN, SK_FN, SK_LOOP, SK_BLOCK, SK_EXPANSION, SK_DEFER };
    // A part of a holder's storage a whole assignment of a value holding no
    // references emptied (§5.1): the part `path` -- field names, each after
    // a '.' -- names under `base`, a holder variable's own storage or a
    // `let` reference's or parameter's pointee, which lies in `container`.
    // The stores into the container before event `at` put nothing there that
    // is still in it, so long as no store into the container since went
    // unrecorded (RecordStore) and no call that may write into the part ran
    // (CallMayWrite), whose callee's stores the record may not show in order
    // (KilledFor).
    struct Kill {
        VarDef *container = nullptr;
        VarDef *base = nullptr;
        string path;
        size_t at = 0;
        bool operator==(const Kill &) const = default;
    };
    // Snapshot of assigned/narrowed for the variables the code between a
    // save and its restore can name (NamedFrames): those of the current
    // frame, of the frames it is lexically nested in, and of the frames the
    // function values it can call were written in, and the globals'
    // narrowing. The other frames on the call path hold variables no code
    // checked meanwhile can name, so a deep call path does not copy them all
    // at every branch.
    struct VarFlow {
        bool assigned = false;
        bool maybeassigned = false;
        TypeExpr *narrowed = nullptr;
        bool operator==(const VarFlow &) const = default;
    };
    struct FlowEntry {
        int index;                            // Into vars, ascending.
        VarDef *var;                          // The variable occupying that index.
        VarFlow state;
        bool operator==(const FlowEntry &) const = default;
    };
    // What a variable that carries an obligation owes (VarDef::lin). It is
    // kept beside the entries, not in them: a snapshot holds its first
    // entries in place, on the native stack of checks that nest as deep as
    // the program's calls, and few variables carry an obligation.
    struct LinearEntry {
        int index;                            // As FlowEntry's.
        VarDef *var;
        LinearFlow flow;
        bool operator==(const LinearEntry &) const = default;
    };
    // The slots of one step of a path that were written (Fill): elements of a
    // fixed array by index, or fields of a struct by place. They run from the
    // sum of `terms`, each a loop's binder times a factor, plus `lo` up to
    // that sum plus `hi`, of the `size` there are.
    struct FillSlots {
        vector<pair<VarDef *, int64_t>> terms;
        int64_t lo = 0;
        int64_t hi = 0;
        int64_t size = 0;
        bool operator==(const FillSlots &) const = default;
    };
    // A part of a local not assigned yet that every path here has written
    // (typecheck_fill.h): what a path through one slot of each step reaches.
    struct Fill {
        VarDef *var = nullptr;
        vector<FillSlots> path;
        bool operator==(const Fill &) const = default;
    };
    // A read of a part of a local that earlier iterations of a loop may have
    // written, judged where the loop ends.
    struct FillNeed {
        Fill fill;
        Node *at = nullptr;
    };
    // A `for` whose iterations a constant range or a fixed array's length
    // counts, from `lo` up to `hi`, by `binder`: null for any other.
    struct FillLoop {
        VarDef *binder = nullptr;
        int64_t lo = 0;
        int64_t hi = 0;
        bool par = false;
        vector<FillNeed> needs;
    };
    struct FlowState {
        small_vector<FlowEntry, 16> locals;
        // Those of `locals` that carry an obligation (VarDef::linear,
        // VarDef::linearborrow), in the same order.
        vector<LinearEntry> lin;
        // The narrowed globals only, in ast.globals order: the others are
        // not narrowed.
        vector<pair<VarDef *, TypeExpr *>> globals;
        bool reachable = true;
        // The body's kills in force (BodyState::kills).
        vector<Kill> kills;
        vector<Fill> fills;   // As BodyState::fills.
        bool operator==(const FlowState &) const = default;
    };
    // The destination of the value under construction (for reference stores):
    // where the storage the value lands in may be (an lvalue's roots).
    struct Dest {
        Roots roots;
        FnSpec *result = nullptr;
        int resultindex = 0;
        // Set while a block's tail is checked: a link needed this location,
        // so adapting the result must preserve where its bytes are built.
        bool *used = nullptr;
        bool varbind = false;  // A reference/slice variable itself: a binding, not a store.
        // The type of the storage the path to it reached, which the slots it
        // fills lie in (Prov::reached); null where it crossed no reference.
        TypeExpr *reached = nullptr;
        // A destination reached through a reference that points nowhere yet
        // (RefProvOf): it has no roots, unlike no destination at all.
        bool unknown = false;
        // The slot a reference to a slice names, which may be a slice
        // variable's own (StoreIntoSlot).
        bool slot = false;
        // A resize's fill value: built once and copied into each slot the
        // resize adds, so no position in the array is its own (§3.9).
        bool fill = false;
        Dest() {}
        Dest(const Roots &r, bool vb = false, TypeExpr *re = nullptr)
            : roots(r), varbind(vb), reached(re), unknown(r.None()) {}
        // A variable's own storage.
        Dest(VarDef *vd, bool vb = false) : varbind(vb) { roots.Set(vd, true); }
    };
    struct Scope {
        int kind = SK_PLAIN;
        int serial = 0;              // Unique per scope opened: tells a later one at its index apart.
        int varbase = 0;
        int fnbase = 0;              // Into localfns.
        Node *node = nullptr;        // The loop / `block` / `defer` for SK_LOOP/SK_BLOCK/SK_DEFER.
        TypeExpr *breaktype = nullptr;
        Val breakvalue;             // Roots and permissions of all valued exits.
        TypeExpr *breakexpected = nullptr;   // The construct's expected value type.
        Dest breakdest;             // Its receiving storage, even inside a statement's branches.
        bool onargpath = false;     // The construct is on argpath, and so are its breaks' values.
        bool onjoinpath = false;    // The same of joinpath.
        bool inreturn = false;      // The construct's value is returned, as are its breaks' values.
        bool hasbreak = false;
        bool valuelessbreak = false;
        // For SK_LOOP/SK_BLOCK: the join of the states at the breaks out of
        // it reached so far, which the construct exits in besides its own
        // exit, if it has one (NoteBreak, JoinBreakFlow).
        FlowState breakflow;
        bool breakflows = false;
        // For SK_LOOP: the join of the states at its back edges so far (the
        // end of the body, every continue), which the next iteration starts
        // in (CheckLoopPasses).
        FlowState backedge;
        bool backedges = false;
        // A `defer` written in it claimed a linear variable (CheckDefer).
        bool linearclaims = false;
        // A `defer` was written in it, at `deferline`: it is pending at
        // every point of the scope after that (CheckSuspension).
        bool hasdefer = false;
        Line deferline;
        // Variables whose narrowing a `defer` written in it may undo: its
        // body runs as the scope is left, before the code after it.
        vector<VarDef *> deferkills;
        // A var initialized with [] learns its element type later in this scope.
        struct PendingGuard {
            VarDecl *decl;
            VarDef *var;
            Block *block;
            size_t idx;
        };
        vector<PendingGuard> pendingguards;
    };

    vector<Frame> frames;
    vector<Scope> scopes;

    // The body of a par for or simd for being checked (§11.3), innermost
    // last. Its iterations run in any order on any thread of the program,
    // so of what the enclosing function and the globals hold the body may
    // write only what no other iteration touches: every captured variable
    // is read-only inside it (ParCapture), but for the element a `for &x`
    // binds, the element at the iteration's index of a captured array and
    // a chunk at it (CheckLValue, CheckBuiltin; ParBody::Owned), and a
    // captured local that one operator accumulates, a reduction
    // (ParCapturedWrite). Ownership stops at a reference or slice stored in
    // the owned place (ParLoaded). What the body calls may have no effect
    // but writes to what it is handed, and a captured array the iterations
    // write may not alias one they read
    // freely (CheckParBody). The rules judge the code of the frame the loop
    // is in; a function called from the body is judged by its summary
    // (FnSpec::effects, FnSpec::outerwrites).
    struct ParBody {
        ForLoop *loop = nullptr;
        int frame = 0;          // The real frame the loop is in.
        int varbase = 0;        // vars.size() at the body's start: variables below are captured.
        int loopscope = 0;      // The loop's own scope: a break may not reach it or beyond.
        set<VarDef *> locals;   // Declared inside the body: the iteration's own.
        set<VarDef *> written;  // Roots of the captured places the body writes (NoteWrite).
        // Mentions of captured variables other than as `a[i]` with the
        // iteration's index, as the receiver of chunk(i, n), or as `a.len`:
        // where a may alias a written root, the iterations race.
        map<VarDef *, vector<Node *>> freeuses;
        // Reads through references and slices loaded out of the enclosing
        // function's or the program's storage (ParLoaded), by the roots they
        // may point into: free uses of those roots.
        map<VarDef *, vector<Node *>> loadeduses;
        // The roots among the written and the used that some write or use
        // reached only as a bound (RootAlt::exact): storage that may be any
        // that outlives the root (MayAliasAlts).
        set<VarDef *> bounded;
        // The free uses that are calls, by the function that names the
        // variable (FnSpec::outerreads), for the diagnostics.
        map<Node *, FnSpec *> readvia;
        // The free uses whose path steps from the variable into a field of a
        // root struct, a storage of its own (RootComponent): that field is
        // what the use reaches, not the whole of the variable.
        map<Node *, vector<VarDef *>> useroots;
        // What the iterations own of the captured arrays (§11.3): the
        // element at the iteration's index (`a[i]`, the loop's own `for &x`)
        // or the chunk at it. Ownership is of one array's own storage, so
        // two of these on different arrays that may be one storage race, and
        // one array is owned one way (CheckParBody).
        struct Owned {
            VarDef *var = nullptr;  // The captured variable the path starts at, if one.
            string path;            // The array as written: `a`, `s.rows`.
            Roots roots;
            // The array is a slice, or the path to it crossed a loaded
            // reference or slice: the storage is behind a view, not the
            // variable's own.
            bool view = false;
            bool chunk = false;
            string shape;           // chunk: the partition as written, `chunk(n)` or `chunk_at(b)`.
            bool written = false;   // Its elements are written (NoteWrite).
            bool seq = false;       // The loop's own sequence.
            // The marked loops around this one an iteration of which owns the
            // array, by the index of an earlier step of the path: bit k for
            // parbodies[k] (LVal::parouter).
            uint32_t outer = 0;
            Node *part = nullptr;   // chunk: the count or the bounds.
            bool partcalls = false; // That expression calls something.
            Node *at = nullptr;
        };
        vector<Owned> owned;
        // Captured locals accumulated by one operation, the reductions, and
        // the only mentions of them the body may make: the writes' targets,
        // and the variable as a min's or max's first argument.
        vector<pair<VarDef *, ReduceOp>> reductions;
        set<Node *> reductionwrites;
        // The calls handed something that holds a reference or slice into
        // what the body captures, one the callee could write through: it
        // may not (NoteHeldArgs), which its summary says once the body is
        // checked.
        struct HeldArg {
            Node *call = nullptr;
            FnSpec *callee = nullptr;
            VarDef *cls = nullptr;      // The callee's class of what is held.
            bool loadonly = false;      // Only a write through a load counts.
            VarDef *into = nullptr;     // A captured root it leads into.
            string param;
        };
        vector<HeldArg> heldargs;
        ReduceOp *Reduction(VarDef *v) {
            for (auto &r : reductions) if (r.first == v) return &r.second;
            return nullptr;
        }
    };
    deque<ParBody> parbodies;
    struct ParScope {
        TypeCheck &tc;
        ParBody *pb = nullptr;
        ParScope(TypeCheck &t, ForLoop *x) : tc(t) {
            if (!x->par) return;
            tc.parbodies.push_back({});
            pb = &tc.parbodies.back();
            pb->loop = x;
            pb->frame = tc.RealFrameIndex();
            pb->varbase = (int)tc.vars.size();
            pb->loopscope = (int)tc.scopes.size() - 1;
        }
        ~ParScope() { if (pb) tc.parbodies.pop_back(); }
    };
    ParBody *CurParBody();
    // The bodies of the marked loops around what is being checked, innermost
    // first: those of the frame it is in. A loop inside another is judged by
    // its own rules and, as a part of the outer loop's body, by that loop's.
    template<typename F> void EachParBody(F f) {
        auto frame = RealFrameIndex();
        for (auto k = parbodies.size(); k-- > 0 && parbodies[k].frame == frame;) f(parbodies[k], k);
    }
    bool ParCapturedIn(ParBody &pb, VarDef *vd);
    bool IsParIndexOf(ParBody &pb, Node *idx);
    void ParOwnedUseIn(ParBody &pb, VarDef *vd, Node *at);
    ParBody *ParIndexOwner(VarDef *vd, Node *idx, size_t &k);
    bool ParCaptured(VarDef *vd);
    void ParCapture(VarDef *vd, Val &v, Node *at);
    void ParCaptureLV(VarDef *vd, LVal &lv, Node *at);
    void ReapplyParCapture(LVal &lv, bool crossed);
    bool IsParIndex(Node *idx);
    void ParOwnedUse(VarDef *vd, Node *at);
    ParBody::Owned *ParOwned(ParBody &pb, VarDef *var, Node *path, const Roots &roots, bool view,
                             Node *at, const string &shape = "");
    void ParInvariant(ParBody &pb, Node *e, const char *what);
    void ParLoaded(Prov &p, Node *at);
    void ParLengthRead(const Val &recv, Node *at, TypeExpr *t);
    void ParCapturedWrite(Node *at, Node *target, LVal &lv, TType op, Node *rhs);
    void ParCapturedAssign(Assign *a, LVal &lv);
    void NoteReduction(VarDef *vd, ReduceOp op, Node *at, Node *target, Node *also = nullptr);
    [[noreturn]] void ParAssignRefused(Node *at, VarDef *vd, bool floatshape);
    static bool ReducibleVar(const VarDef *vd);
    void NoteWrite(const Roots &r, VarDef *basevar);
    void NoteOuterRead(VarDef *vd);
    void NoteEffect(int bits);
    SFunction *Writer();
    void PropagateEffects(FnSpec *callee);
    void NoteOpaque();
    void CheckParBody(ForLoop *x, ParBody &pb);
    bool MayAlias(VarDef *a, VarDef *b);
    bool MayAliasOwners(VarDef *a, VarDef *b);
    bool MayAliasAlts(const RootAlt &a, const RootAlt &b);
    bool MayAliasIn(ParBody &pb, VarDef *a, VarDef *b);
    bool HoldsWritableSlot(TypeExpr *t);
    bool LeadsToWritableSlot(TypeExpr *t);
    void ParSlotLoaded(const Roots &slot, Prov &view, Node *at);
    void NoteOuterLoads(const Roots &r);
    Roots ReachHeld(const Roots &held, bool followbounds = false);
    vector<RootAlt> ParAlts(const Roots &r);
    bool NamedBefore(VarDef *x, VarDef *y);
    void NoteLoaded(Prov &p, Node *at);
    void ParUseRoots(LVal &lv);
    void NoteHeldArgs(FnSpec *spec, vector<Val> &argvals, Node *callnode);
    void ParCallResult(FnSpec *spec, const Roots &ret, vector<Val> &argvals, Val &v, Node *at);
    TypeExpr *FlatPointee(TypeExpr *pt);
    bool TypesOverlap(TypeExpr *a, TypeExpr *b);
    bool ApartByType(TypeExpr *pa, bool byteviewa, TypeExpr *pb, bool byteviewb);
    FnSpec *ClassSpecOf(VarDef *cls);
    int ActivationOf(FnSpec *sp);
    bool OutsideActivation(VarDef *v);
    VarDef *AnyGlobal();
    bool ClassPointees(VarDef *cls, vector<TypeExpr *> &out, FnSpec *sp = nullptr);
    int ClassParam(VarDef *cls, FnSpec *sp = nullptr);
    string ClassParamName(VarDef *w);
    bool ClassDistinct(VarDef *cls, FnSpec *sp = nullptr);
    static const char *ParName(const ForLoop *x) {
        return x->par & PF_PAR ? (x->par & PF_SIMD ? "par simd for" : "par for") : "simd for";
    }
    static int BuiltinEffects(int kind) {
        switch (kind) {
            case B_PRINT: return E_IO | E_STACK;
            case B_STR: return E_STACK;
            case B_QPUT: case B_QGET: case B_QPOLL: case B_QLIMIT: return E_QUEUE;
            case B_THREAD_SPAWN: case B_THREAD_SPAWN_CONTAINED: case B_THREAD_WAIT: return E_THREAD;
            case B_EXIT: return E_EXIT;
            default: return 0;
        }
    }
    static const char *EffectName(int bits) {
        if (bits & E_IO) return "prints";
        if (bits & E_QUEUE) return "uses a queue";
        if (bits & E_THREAD) return "starts or waits for a worker";
        if (bits & E_EXIT) return "exits the program";
        if (bits & E_EXTERN) return "calls an extern fn not declared pure";
        return "needs a data stack for a variable-size local or temporary";
    }
    // The open blocks, outermost first, and the statement each is at: a
    // shrink asks whether a holder is mentioned again after that point
    // (UsedAfter, §5.1).
    struct BlockPos {
        Block *block = nullptr;
        size_t idx = 0;             // The statement being checked; stmts.size() at the tail.
        int scopeidx = 0;           // The block's own scope.
    };
    vector<BlockPos> blockpos;
    // Checks a block's statements, keeping blockpos current; the tail is
    // the caller's to check, inside the same BlockScope.
    struct BlockScope {
        TypeCheck &tc;
        BlockScope(TypeCheck &_tc, Block *b) : tc(_tc) {
            tc.blockpos.push_back({ b, 0, (int)tc.scopes.size() - 1 });
        }
        ~BlockScope() { tc.blockpos.pop_back(); }
    };
    void CheckStmts(Block *b);
    size_t expansionsize = 0;
    Node *ExpansionConstant(Node *n, set<VarDecl *> &visiting,
                            const char *what = "const for source");
    void ExpandConstFor(ConstFor *cf, const function<void(ExpansionClone &)> &emit);
    Block *ExpandStatements(ConstFor *cf);
    // What the condition being evaluated is one of, for its errors.
    const char *constcondition = "const if condition";
    bool ConstCondition(Node *n);
    bool ConstComparison(Binary *b);
    bool ConstQueryValue(ConstQuery *q);
    ConstIfBranch *SelectBranch(ConstIf *ci);
    Block *ExpandSelection(ConstIf *ci);
    Block *ExpandAssertion(ConstAssert *ca);
    void ExpandInitializers(vector<FieldInit> &inits);
    void ExpandArms(vector<MatchArm> &arms);
    bool IsValuelessTail(const Node *n);
    vector<SFunction *> MentionSearchFunctions();
    // Syntax only. Identifiers can name a variable or a local function,
    // while the f in x.f() is only a candidate for local function lookup.
    struct BodyMentions {
        unordered_map<string_view, bool> names;  // true if used as an Ident
        vector<SFunction *> nested;
        void Collect(Node *n);
    };
    unordered_map<SFunction *, BodyMentions> bodymentions;
    bool MentionsName(Node *n, string_view name, set<SFunction *> &seen,
                      optional<vector<SFunction *>> &functions, bool cached = true);
    bool EscapingContinue(Node *n);
    bool UsedAfter(VarDef *v);
    using UsedAfterCache = unordered_map<VarDef *, bool>;
    bool UsedAfter(VarDef *v, UsedAfterCache *cache);

    // The node being checked and every node it is nested in, innermost last,
    // from the statement being checked outward (CheckStmt, CheckV,
    // CheckLValue), each with how many of its operands have been evaluated
    // so far (`pos`), which is where the operand being checked stands. What
    // a rule at some point of a statement asks about the rest of the
    // statement it derives from this and from the values recorded per node
    // (`nodevals`): the values evaluated before that point and still live --
    // the earlier operands of every node on the path, which their parents
    // consume after the point (HeldOperands, §5.1, §5.2) -- and the parts
    // that run after it (LaterOperands, UsedAfter). Nothing is recorded
    // along the way, so no construct can be left out.
    struct PathEntry {
        Node *node;
        int idx;     // Its index among its parent's operands, or -1.
        int pos;     // Operands evaluated so far.
        // A call resolving its overload: its operands are checked for their
        // types, and the values it keeps are those its phase 2 checks.
        bool discovering = false;
        // The frame checking it, whose variables and lexical parents' its
        // names are (UsedAfter).
        int frame = 0;
    };
    struct Discovering {
        TypeCheck &tc;
        Node *node;
        Discovering(TypeCheck &t, Node *n) : tc(t), node(n) { Set(true); }
        ~Discovering() { Set(false); }
        void Set(bool on) {
            if (!tc.cur.nodepath.empty() && tc.cur.nodepath.back().node == node)
                tc.cur.nodepath.back().discovering = on;
        }
    };
    struct NodeScope {
        TypeCheck &tc;
        Node *node;
        bool pushed;
        NodeScope(TypeCheck &t, Node *n) : tc(t), node(n), pushed(t.Descend(n)) {}
        ~NodeScope() { if (pushed) tc.Ascend(node); }
    };
    bool Descend(Node *n);
    void Ascend(Node *n);
    // The checked value of every expression that points somewhere, by node.
    flat_map<Node *, Val> nodevals;
    void RecordVal(Node *n, const Val &v) {
        if (!v.None() || v.holderset) nodevals[n] = v;
    }
    // How a parent consumes an operand after its later operands ran: as its
    // value (a reference or slice, a holder's references), as a view of an
    // array's elements too (`==`), as the elements it indexes or slices, as
    // a builtin's receiver, as the location an assignment writes, or as the
    // sequence a `for` walks while its body runs.
    enum HoldKind { HK_NONE, HK_VALUE, HK_VIEW, HK_ELEMS, HK_RECEIVER, HK_LOCATION,
                    HK_SEQUENCE };
    template<typename F> void ForOperands(Node *n, F f);
    int OperandIndex(Node *parent, Node *child, int next = -1);
    // A value evaluated earlier in the statement and still live: a reference
    // or slice, a view of an array's elements, a holder's references, or an
    // assignment's location, which is only the slot the value lands in (what
    // the slot holds now is overwritten, so a shrink does not reach it).
    struct Held {
        Node *node;
        Val v;
        bool location = false;
        // The builtin (print, str, format) rendering `node`, which runs the
        // format overloads of its parts meanwhile.
        const char *render = nullptr;
        // `v` views the elements of `node`, which its parent reads.
        bool elems = false;
        // The `for` whose body runs meanwhile, which walks `node`, its
        // sequence, in place, or, where `reread`, loads the reference or
        // slice `node` is out of storage again on every iteration.
        ForLoop *loop = nullptr;
        bool reread = false;
        // `v` is a reference to what the rendering walks in place
        // (BodyState::renderwalks): not the path to a resizable, which a
        // shrink leaves in place, but its parts as the walk read them.
        bool inplace = false;
        // `node` is the place a `replace` writes, not an assignment's.
        bool replaced = false;
    };
    template<typename F> void HoldAs(Node *n, const Val &v, HoldKind kind, Node *parent,
                                     const char *render, F f);
    template<typename F> void HoldForSequence(ForLoop *fl, const Val &v, F f);
    template<typename F> void HeldOperands(F f);
    template<typename F> void LaterOperands(F f);
    template<typename F> void AfterHead(Node *n, Node *next, F f);
    vector<VarDef *> vars;                            // All in-scope variables, all frames.
    vector<pair<int, SFunction *>> localfns;          // Nested fns, with their scope index.
    // The overload sets of nested functions bound as function values
    // (FnValBind::set), and those `return ... from` names (FnSpec::Need): one
    // copy of each, so that equal sets compare equal.
    std::set<vector<SFunction *>> fnsets;
    int scopeserial = 0;
    deque<DeclSite> declsites;
    // The latest declaration site of each nested function, by the
    // environment it is declared in: a call specializes it there.
    map<pair<FnSpec *, SFunction *>, DeclSite *> declsiteof;
    bool reachable = true;
    // Every global ever narrowed (NoteNarrowed), in ast.globals order: the
    // only globals whose narrowed can be set, which the flow snapshots and
    // a call's environment walk instead of every global.
    vector<VarDef *> narrowedglobals;
    // Checking what a return, or the body's tail, gives the caller: the
    // function's own locals move. The statements, conditions, scrutinees
    // and loops inside it are no part of that value; a valued block or loop
    // keeps the flag for its breaks' values (Scope::inreturn).
    bool inreturn = false;
    // Restore the enclosing value on scope exit, including error recovery.
    template<typename T> struct Saved {
        T &var;
        T saved;
        Saved(T &v, T val) : var(v), saved(std::move(v)) { var = std::move(val); }
        ~Saved() { var = std::move(saved); }
    };
    using FlagScope = Saved<bool>;
    Dest curdst;
    vector<Dest> callresultdsts;
    bool callforwarding = false;
    TypeExpr *callresulttype = nullptr;
    // A whole multi-result call's receivers, installed by a binding or return.
    Node *multidestnode = nullptr;
    vector<Dest> multidests;
    bool recordingrelative = false;
    Dest ResultDest(FnSpec *spec, int index = 0) {
        Dest d;
        d.result = spec;
        d.resultindex = index;
        return d;
    }
    bool RelativeDestination(const Roots &source, Dest dest, Node *at, bool record,
                             bool forwarding = false);
    void CheckCalleeRelative(Call *call, FnSpec *spec, vector<Val> &args);
    bool ResultLayoutFits(TypeExpr *from, TypeExpr *to);
    // Root owners construct only as a declaration's immediate initializer.
    // A destination alone is insufficient: a block/call can inherit it.
    Node *rootinit = nullptr;
    VarDef *rootowner = nullptr;
    struct RootInitScope {
        TypeCheck &tc;
        Node *init;
        VarDef *owner;
        RootInitScope(TypeCheck &t, Node *n, VarDef *v)
            : tc(t), init(t.rootinit), owner(t.rootowner) { t.rootinit = n; t.rootowner = v; }
        ~RootInitScope() { tc.rootinit = init; tc.rootowner = owner; }
    };
    // Whether the value being checked lands in a typed slot -- a field, an
    // element, an annotated variable, an assignment target -- whose declared
    // constness a read-only reference or slice must match (§9.5). A call
    // argument or a return value is not one: a parameter's or result's
    // constness is inferred per instantiation.
    bool constslot = false;
    struct SlotScope {
        TypeCheck &tc;
        bool saved;
        SlotScope(TypeCheck &t, bool slot) : tc(t), saved(t.constslot) { tc.constslot = slot; }
        ~SlotScope() { tc.constslot = saved; }
    };
    // The destination in force while a scope runs; the enclosing one returns
    // on exit, an error's throw included.
    struct DestScope {
        TypeCheck &tc;
        Dest saved;
        DestScope(TypeCheck &t, Dest d) : tc(t), saved(t.curdst) { tc.curdst = d; }
        ~DestScope() { tc.curdst = saved; }
    };
    // Sentinel root outlived by everything: what a reference variable not
    // bound yet points at (RefRootOf). A temporary has a root of its own
    // (TempRoot).
    VarDef *temproot = nullptr;
    // Stands for the storage of any global among a marked loop's roots: what
    // a null root that only bounds names (RootCandidates), the globals whose
    // declarations are not checked yet.
    VarDef *anyglobal = nullptr;
    TypeExpr *fntype = nullptr;  // Shared type of function values.
    TypeExpr *u8slice = nullptr; // A slice of u8.
    TypeExpr *cu8slice = nullptr; // `const u8[:]`: the type of a string literal (§3.7).
    TypeExpr *nulltype = nullptr;  // Placeholder type of a bare null literal.

    // ------------------------------------------------------------------
    // Errors, with the compile-time instantiation chain (§7.7).

    static string Where(const Ast &ast, Line l) {
        if (l.fileidx < 0 || l.fileidx >= (int)ast.sources.size()) return "?";
        return cat(ast.sources[l.fileidx].first, ":", l.line);
    }
    string Where(Line l) { return Where(ast, l); }

    // Whether declared type t names type variable `name` where Subst replaces
    // it, so that the substituted type shows what the variable is bound to.
    static bool NamesGeneric(const TypeExpr *t, string_view name) {
        switch (t->kind) {
            case TY_GENERIC: return t->named->name == name;
            case TY_STRUCT:
                for (auto a : t->struc->args) if (NamesGeneric(a, name)) return true;
                return false;
            case TY_ENUM:
                for (auto a : t->enu->args) if (NamesGeneric(a, name)) return true;
                return false;
            case TY_ARRAY:   return t->arr->sizeparam == name || NamesGeneric(t->arr->sub, name);
            case TY_SLICE:   return NamesGeneric(t->sub, name);
            case TY_REF:     return NamesGeneric(t->ref->sub, name);
            case TY_VARIANT: return NamesGeneric(t->var->adt, name);
            default:         return false;
        }
    }

    static constexpr int MAXCHAIN = 20;

    string_view ActiveExpansionTrace() {
        for (auto i = cur.nodepath.rbegin(); i != cur.nodepath.rend(); ++i)
            if (!i->node->expansiontrace.empty()) return i->node->expansiontrace;
        return {};
    }
    [[noreturn]] void Error(Line l, const string &msg) {
        ErrorIn(LocOf(l), msg, Chain(ActiveExpansionTrace()));
    }

    bool StdlibLocation(DiagLoc at) const { return ast.StdlibFile(at.fileidx); }

    void LibraryCallLocation(Diagnostic &d) {
        if (!StdlibLocation(d.where)) return;
        for (auto &related : d.related) {
            if (related.where.fileidx < 0 || StdlibLocation(related.where)) continue;
            auto definition = d.where;
            d.where = related.where;
            d.related.insert(d.related.begin(), { definition, "while checking this standard library expression" });
            return;
        }
    }

    // An error at code checked earlier, with the instantiation chain taken
    // there: how a check made once the whole program has been reports one.
    // The text echoes the offending source line, with a caret under the
    // node, and then the chain.
    [[noreturn]] void ErrorIn(DiagLoc where, const string &msg,
                              vector<Diagnostic::Related> chain, Diagnostic::Fix fix = {}) {
        for (auto &w : cur.pendingwarnings) if (!w.cast) PrintWarning(w);
        cur.pendingwarnings.clear();
        Diagnostic d;
        d.where = where;
        d.message = msg;
        d.related = std::move(chain);
        d.fix = fix;
        LibraryCallLocation(d);
        d.text = ast.DiagnosticText(d);
        throw CompileError { d.text, { d } };
    }

    // A `.` with no name after it (Dot::incomplete), which the parser
    // reported: its object is checked, for the type a completion asks
    // for, and the body ends here. An enum's name before the `.` is no
    // value; a completion reads its variants from the declaration.
    [[noreturn]] void IncompleteDot(Dot *d) {
        auto isenum = false;
        if (auto id = Is<Ident>(d->obj); id && id->expansionerror.empty()) {
            const FnValBind *fb;
            isenum = !LookupVar(id->name, id->ns) && !LookupTypeParam(id->name, fb) && !fb &&
                     ast.LookupEnum(id->name, id->ns);
        }
        if (!isenum) {
            auto ov = CheckV(d->obj, nullptr);
            d->obj->exprtype = ov.type;
        }
        throw Abandoned {};
    }

    // What an error reports after its message: the const for expansions
    // `trace` names, then the instantiation chain.
    vector<Diagnostic::Related> Chain(string_view trace) {
        vector<Diagnostic::Related> chain;
        AppendTrace(chain, trace);
        InstantiationChain(chain, trace);
        return chain;
    }

    // A trace is lines of "\n  in const for ..." (ExpandConstFor): one
    // entry each, at no known place.
    static void AppendTrace(vector<Diagnostic::Related> &chain, string_view trace) {
        while (!trace.empty()) {
            if (trace.substr(0, 3) == "\n  ") trace.remove_prefix(3);
            auto next = trace.find("\n  ");
            chain.push_back({ {}, string(trace.substr(0, next)) });
            if (next == string_view::npos) break;
            trace.remove_prefix(next);
        }
    }

    static bool ShowFrame(vector<Diagnostic::Related> &out, int nth, int chain) {
        if (chain <= MAXCHAIN || nth <= MAXCHAIN / 2 || nth > chain - MAXCHAIN / 2) return true;
        if (nth == MAXCHAIN / 2 + 1)
            out.push_back({ {}, cat("... ", chain - MAXCHAIN, " more instantiations") });
        return false;
    }

    static Diagnostic::Related Instantiation(const Ast &ast, SFunction *sf, FnSpec *sp, Line call) {
        string s = sf->isthread ? "in thread_fn " : "in fn ";
        if (!sp) Append(s, sf->qname, "()");
        else DumpInstance(ast, s, sf, sp->argtypes, sp->litparams, sp->bindings, sp->fnvals);
        Append(s, " instantiated from ", Where(ast, call));
        return { LocOf(call), std::move(s) };
    }

    // The compile-time call path, innermost first: one entry per
    // instantiation, at the call that made it.
    void InstantiationChain(vector<Diagnostic::Related> &out, string_view lasttrace = {}) {
        // A long chain shows its innermost and outermost instantiations.
        auto chain = 0, nth = 0;
        for (auto &f : frames) chain += f.sf && !f.isfunval;
        for (auto i = (int)frames.size() - 1; i > 0; i--) {
            auto &f = frames[i];
            if (!f.expansiontrace.empty() && f.expansiontrace != lasttrace) {
                AppendTrace(out, f.expansiontrace);
                lasttrace = f.expansiontrace;
            }
            if (f.defaultfn) {
                out.push_back({ LocOf(f.callline),
                                cat("in the default of parameter ",
                                    f.defaultfn->params[f.defaultparam].name, " of ",
                                    f.defaultfn->qname, ", for the call at ", Where(f.callline)) });
                continue;
            }
            if (f.defaultfield) {
                out.push_back({ LocOf(f.defaultlit->line),
                                cat("in the default of field ", f.defaultfield->name, " of ",
                                    LitTypeStr(f.defaultlit, f.defaultowner),
                                    ", for the construction at ", Where(f.defaultlit->line)) });
                continue;
            }
            if (!f.sf || f.isfunval) continue;
            if (!ShowFrame(out, ++nth, chain)) continue;
            if (f.sf->coro) {
                // A coroutine's body, checked as its resume function: for a
                // resume, or to lay out its frame for whatever first needed
                // that, which is no caller of it.
                string s = cat("in coro fn ", f.sf->qname);
                auto listed = false;
                for (auto &[n, t] : f.spec ? f.spec->bindings : decltype(f.spec->bindings) {}) {
                    Append(s, listed ? ", " : "<", n, " = ");
                    DumpShort(s, t);
                    listed = true;
                }
                if (listed) s += ">";
                auto layout = f.spec && f.spec->layoutcheck;
                // A frame its own declaration instantiates has no other
                // place that needed it.
                auto self = layout && f.callline.line == f.sf->coro->line.line &&
                            f.callline.fileidx == f.sf->coro->line.fileidx;
                if (!self)
                    Append(s, layout ? ", whose frame is laid out for " : ", resumed at ",
                           Where(f.callline));
                out.push_back({ LocOf(f.callline), std::move(s) });
                if (layout) break;
                continue;
            }
            out.push_back(Instantiation(ast, f.sf, f.spec, f.callline));
        }
    }

    // A specialization as a diagnostic names it. The argument types show the
    // bindings of type variables a parameter type names; the others are
    // listed, and so are the bound function values (`size<T = f64>()`,
    // `apply<F = wide>(i64)`), or distinct specializations would print alike.
    static void DumpInstance(const Ast &ast, string &s, SFunction *sf,
                             const vector<TypeExpr *> &argtypes, const vector<int> &litparams,
                             const vector<pair<string_view, TypeExpr *>> &bindings,
                             const vector<pair<string_view, FnValBind>> &fnvals) {
        s += sf->qname;
        auto listed = false;
        auto item = [&](string_view n) {
            Append(s, listed ? ", " : "<", n, " = ");
            listed = true;
        };
        for (auto &g : sf->generics) {
            for (auto &[n, fb] : fnvals) {
                if (n != g.name) continue;
                item(n);
                auto fv = fb.fv;
                if (fb.named) s += fb.named->qname;
                else if (fv) Append(s, "{block at ", Where(ast, fv->line), ":", fv->line.col, "}");
                else s += "?";
            }
            auto named = false;
            for (auto &p : sf->params) named |= p.type && NamesGeneric(p.type, g.name);
            if (named) continue;
            for (auto &[n, t] : bindings) {
                if (n != g.name) continue;
                item(n);
                DumpShort(s, t);
            }
        }
        if (listed) s += ">";
        s += "(";
        for (size_t j = 0; j < argtypes.size(); j++) {
            if (j) s += ", ";
            for (auto li : litparams) if (li == (int)j) s += "literal ";
            DumpShort(s, argtypes[j]);
        }
        s += ")";
    }

    // A type as a diagnostic shows it: cut short past any useful length.
    static void DumpShort(string &s, const TypeExpr *t) {
        auto limit = s.size() + 200;
        t->Dump(s, limit);
        if (s.size() > limit) {
            s.resize(limit);
            s += "...";
        }
    }

    [[noreturn]] void Error(const Node *n, const string &msg) {
        ErrorIn(LocOf(n), msg,
                Chain(n->expansiontrace.empty() ? ActiveExpansionTrace() : n->expansiontrace));
    }

    // An error that changing the declaration of `name` resolves
    // (Diagnostic::fix). Not a defaulted parameter of Error: that would take
    // room in every caller's frame, which the checker's recursion is short of.
    [[noreturn]] void FixError(const Node *n, const string &msg, const string_view &name, bool byref) {
        ErrorIn(LocOf(n), msg,
                Chain(n->expansiontrace.empty() ? ActiveExpansionTrace() : n->expansiontrace),
                { name, byref });
    }
    // An error about a write through vd, which may be a by-value binder.
    [[noreturn]] void CopyError(const Node *n, const string &msg, const VarDef *vd) {
        FixError(n, msg, vd && vd->copywritable ? vd->name : string_view(), true);
    }

    // A warning, about node `at` as the source has it; or, where `cast` is
    // set, a check's verdict on that explicit cast as the source has it
    // (CastVerdict): redundant, the message saying why, with the cast it
    // was judged at, which has to stay; or not.
    struct Warning {
        Diagnostic diag;
        const Node *at = nullptr;
        const AsCast *cast = nullptr;
        bool redundant = false;
        const AsCast *dependson = nullptr;
    };
    // A check that phase 2 of a call repeats leaves its warnings to that
    // repetition (BindBranchesByRef).
    bool quiet = false;
    void Warn(const Node *n, const string &msg) {
        if (quiet) return;
        Warning w;
        w.diag.where = LocOf(n);
        w.diag.message = msg;
        if (StdlibLocation(w.diag.where)) {
            w.diag.related = Chain(n->expansiontrace);
            LibraryCallLocation(w.diag);
        }
        w.at = n->Origin();
        if (WarningsHeld()) {
            cur.pendingwarnings.push_back(std::move(w));
            return;
        }
        PrintWarning(w);
    }
    // Warnings wait while a check may yet be repeated: a loop's pass
    // (CheckLoopPasses), or a construct's first check of its branches
    // (CheckJoin). The repetition's warnings are the ones that stand. A
    // verdict on a cast waits for all of that cast's checks
    // (ReportRedundantCasts).
    bool WarningsHeld() { return !cur.looppasses.empty() || cur.joinprobes > 0; }
    void FlushWarnings() {
        for (auto &w : cur.pendingwarnings) {
            if (w.cast) castverdicts.push_back(std::move(w));
            else PrintWarning(w);
        }
        cur.pendingwarnings.clear();
    }
    // Other checks are repeated with every check's warnings standing, which
    // gives the same ones again: a call's argument, checked for its overload
    // and again against its parameter (ResolveCall), with every call nested
    // in it; a receiver, checked for its call and again by the builtin taking
    // it (CheckPrintable); a cycle's body, in every round (CheckSpecBody).
    // Clones of one node give its warnings as well: a specialization's body,
    // and a default or a function value's body at each check of a call. A
    // warning prints once for the node as the source has it, where a check
    // first gives it.
    set<pair<const Node *, string>> warned;
    void PrintWarning(const Warning &w) {
        if (warned.insert({ w.at, w.diag.message }).second) ast.Warn(w.diag);
    }

    string TypeStr(const TypeExpr *t) {
        // No program names the type of a [] nothing gave an element type; it
        // shows as the literal.
        if (IsUntypedEmptyArray(t)) return "[]";
        string s;
        t->Dump(s);
        return s;
    }

    // The type struct or variant literal sl builds, whose value is a `selft`
    // (an enum for a variant in fixed mode), as a diagnostic names it.
    string LitTypeStr(const StructLit *sl, const TypeExpr *selft) {
        auto s = TypeStr(selft);
        if (selft->kind == TY_ENUM) Append(s, ".", sl->variant->name);
        return s;
    }

    // ------------------------------------------------------------------
    // Constant expression evaluation: array sizes, match arm bounds, literal
    // fit. Understands literals, arithmetic, `let` globals, and the `.len` and
    // `.cap` of globals their declarations fix.

    // A size, fill count or match pattern `at` (a `what`), which takes the
    // named constants its expression names at their initializers' values
    // (RelyOnConstant). `named`: the one the expression itself names whose
    // initializer is being evaluated.
    struct ConstUse {
        Node *at;
        const char *what;
        VarDef *named = nullptr;
        // One evaluation may reach an initializer along many paths. Its value
        // and literal adaptability are stable for this use, even when the
        // global declarations have not all been checked yet.
        optional<unordered_map<VarDecl *, pair<Val, bool>>> integers = {};
    };

    bool ConstIntValue(Node *n, Val &v, bool &literal, set<VarDecl *> &visiting,
                       ConstUse *use = nullptr);
    bool ConstExtent(Ident *id, bool cap, int64_t &extent, set<VarDecl *> &visiting,
                     ConstUse *use);

    bool ConstInt(Node *n, int64_t &v, ConstUse *use = nullptr) {
        Val value;
        bool literal;
        set<VarDecl *> visiting;
        if (!ConstIntValue(n, value, literal, visiting, use)) return false;
        v = value.ival;   // Keep all 64 bits: u64 match patterns also use this path.
        return true;
    }

    int64_t ConstIntOrError(Node *n, const char *context) {
        int64_t v;
        ConstUse use { n, context };
        if (!ConstInt(n, v, &use))
            Error(n, cat("constant integer expression expected for ", context));
        return v;
    }

    // Evaluated A_FIXED size / A_LIMITED capacity, cached in the shared detail.
    int64_t ArraySize(TypeArray *a) {
        if (!a->sizeparam.empty()) Error(a->sizeexpr, cat("unbound integer generic parameter ", a->sizeparam));
        if (a->size < 0 && a->sizeexpr) {
            auto v = ConstIntOrError(a->sizeexpr, "array size");
            if (v < 0) Error(a->sizeexpr, "array size cannot be negative");
            a->size = v;
        }
        if (a->sizeexpr && a->size > MAX_VALUE_SIZE)
            Error(a->sizeexpr, cat("array size ", a->size, " exceeds the 2^48 element limit (§10.4)"));
        return a->size;
    }

    // What a type is that takes no bytes of a layout, though C has no empty
    // arrays or structs and gives it some (C.2): a fixed array, or a limited
    // one of static capacity, with no element slots, or a variant type with
    // no fields. Null for any other type. Never a field or an element (§3.4).
    const char *ZeroSizeKind(TypeExpr *t) {
        if (t->kind == TY_VARIANT && EmptyLayout(t->var->variant->fields))
            return "a variant type with no fields";
        if (t->kind == TY_ARRAY && (t->arr->akind == A_FIXED || t->arr->akind == A_LIMITED) &&
            ArraySize(t->arr) == 0)
            return "a zero-length array";
        return nullptr;
    }
    void NoZeroSizeElement(TypeExpr *t, Line l) {
        if (auto zs = ZeroSizeKind(t))
            Error(l, cat("an element cannot be ", zs, ": ", TypeStr(t), " (§3.4)"));
    }

    // The names in sizes, capacities, fill counts and match patterns, which
    // ConstIntValue takes as globals, checked where they are written.
    void ConstName(Ident *id, const char *what);
    void ConstNames(Node *n, const char *what);
    void ConstNamesIn(TypeExpr *t, const vector<GenericParam> *own = nullptr);
    void SignatureNames(const vector<Param> &params, const vector<TypeExpr *> &rets,
                        const vector<GenericParam> &generics);
    void TypeParamSizes(TypeExpr *t, const vector<GenericParam> &generics);
    int64_t FillCount(Node *n);

    // Calls f(id, what) for each name constant expression n takes, where
    // ConstIntValue would look it up: as an operand of the arithmetic it folds.
    template<typename F> void ConstExprNames(Node *n, const char *what, F f) {
        if (auto id = Is<Ident>(n)) {
            f(id, what);
        } else if (auto u = Is<Unary>(n)) {
            ConstExprNames(u->child, what, f);
        } else if (auto b = Is<Binary>(n)) {
            ConstExprNames(b->left, what, f);
            ConstExprNames(b->right, what, f);
        } else if (auto d = Is<Dot>(n)) {
            if (auto obj = Is<Ident>(d->obj)) f(obj, what);
        }
    }

    // The same for the sizes and capacities written in type t. An alias's
    // use stands for the alias's type, written where the alias is declared.
    template<typename F> void SizeNames(TypeExpr *t, F f) {
        if (t->aliasuse) return;
        switch (t->kind) {
            case TY_ARRAY:
                if (t->arr->sizeexpr)
                    ConstExprNames(t->arr->sizeexpr,
                                   t->arr->akind == A_LIMITED ? "array capacity" : "array size", f);
                SizeNames(t->arr->sub, f);
                return;
            case TY_SLICE: SizeNames(t->sub, f); return;
            case TY_REF: SizeNames(t->ref->sub, f); return;
            case TY_STRUCT: for (auto a : t->struc->args) SizeNames(a, f); return;
            case TY_ENUM: for (auto a : t->enu->args) SizeNames(a, f); return;
            case TY_VARIANT: SizeNames(t->var->adt, f); return;
            case TY_FN:
                for (auto a : t->fn->args) SizeNames(a, f);
                for (auto r : t->fn->rets) SizeNames(r, f);
                return;
            default: return;
        }
    }

    // ------------------------------------------------------------------
    // Type equality on concrete (post-substitution) types.

    bool TypeEq(TypeExpr *a, TypeExpr *b) {
        if (a == b) return true;
        if (a->kind != b->kind || a->cq != b->cq || a->lq != b->lq) return false;
        switch (a->kind) {
            case TY_INT:  return a->intstorage == b->intstorage && SameIndex(a, b);
            case TY_FLT:  return a->fltstorage == b->fltstorage;
            case TY_CONSTARG: return a->constarg == b->constarg;
            case TY_BOOL: case TY_VOID: return true;
            case TY_FN:
                return a->fn->has_sig == b->fn->has_sig &&
                       TypeArgsEq(a->fn->args, b->fn->args) && TypeArgsEq(a->fn->rets, b->fn->rets);
            case TY_STRUCT: {
                if (a->struc->st != b->struc->st) return false;
                return TypeArgsEq(a->struc->args, b->struc->args);
            }
            case TY_ENUM: {
                if (a->enu->en != b->enu->en || a->enu->varmode != b->enu->varmode) return false;
                return TypeArgsEq(a->enu->args, b->enu->args);
            }
            case TY_ARRAY: {
                auto &x = *a->arr, &y = *b->arr;
                if (x.akind != y.akind || !TypeEq(x.sub, y.sub)) return false;
                if (!x.sizeparam.empty() || !y.sizeparam.empty()) return x.sizeparam == y.sizeparam;
                switch (x.akind) {
                    case A_FIXED:   return ArraySize(a->arr) == ArraySize(b->arr);
                    case A_VAR: {
                        auto ls = [](int s) { return s < 0 ? IS_U32 : (IntStorage)s; };
                        return ls(x.lenstorage) == ls(y.lenstorage);
                    }
                    case A_LIMITED: {
                        auto xs = x.sizeexpr ? ArraySize(a->arr) : -1;
                        auto ys = y.sizeexpr ? ArraySize(b->arr) : -1;
                        return xs == ys;
                    }
                    default: return true;
                }
            }
            case TY_SLICE: return TypeEq(a->sub, b->sub);
            case TY_REF:
                // The pool is part of a relative reference's identity: offsets
                // measured from different bases are different encodings (§3.9).
                return TypeEq(a->ref->sub, b->ref->sub) && a->ref->optional == b->ref->optional &&
                       a->ref->lenstorage == b->ref->lenstorage && a->ref->pool == b->ref->pool;
            case TY_VARIANT:
                return a->var->variant == b->var->variant && TypeEq(a->var->adt, b->var->adt);
            case TY_GENERIC:
                if (a->named->opaque || b->named->opaque) return a->named == b->named;
                return a->named->name == b->named->name;
            default: assert(false); return false;
        }
    }

    // Equal but for the constness of the type itself: what a parameter or
    // result accepts, since its constness is inferred per instantiation, and
    // what a copy of a value drops (§9.5). Constness nested deeper is part
    // of the type.
    bool TopConstEq(TypeExpr *a, TypeExpr *b) {
        if (a->cq == b->cq) return TypeEq(a, b);
        TypeExpr ta = *a, tb = *b;
        ta.cq = tb.cq = false;
        return TypeEq(&ta, &tb);
    }

    bool TypeArgsEq(vector<TypeExpr *> &a, vector<TypeExpr *> &b) {
        if (a.size() != b.size()) return false;
        for (size_t i = 0; i < a.size(); i++) if (!TypeEq(a[i], b[i])) return false;
        return true;
    }

    // Two enum types of one ADT, whichever mode each is in, which TypeEq
    // tells apart.
    bool SameAdt(TypeExpr *a, TypeExpr *b) {
        return a->enu->en == b->enu->en && TypeArgsEq(a->enu->args, b->enu->args);
    }

    // Generic bindings bind each name once, in whatever order explicit type
    // arguments and inference produced them.
    bool BindingsEq(vector<pair<string_view, TypeExpr *>> &a,
                    vector<pair<string_view, TypeExpr *>> &b) {
        if (a.size() != b.size()) return false;
        for (auto &[n, t] : a) {
            auto same = false;
            for (auto &[m, u] : b)
                if (m == n) { same = TypeEq(t, u); break; }
            if (!same) return false;
        }
        return true;
    }

    // ------------------------------------------------------------------
    // Generic substitution. Bindings are searched lexically: the current
    // frame's lexical spec, then its lexical parents (nested fns see the
    // enclosing function's generics).

    TypeExpr *LookupBinding(string_view name) {
        for (auto sp = frames.back().lexspec; sp; sp = sp->lexparent)
            for (auto &[n, t] : sp->bindings) if (n == name) return t;
        return nullptr;
    }

    // The innermost type parameter of the name in scope, as an expression
    // names it (§11.1): one bound to a type returns the type, one bound to a
    // function value sets `fn`.
    TypeExpr *LookupTypeParam(string_view name, const FnValBind *&fn) {
        fn = nullptr;
        for (auto sp = frames.back().lexspec; sp; sp = sp->lexparent) {
            for (auto &[n, fv] : sp->fnvals) if (n == name) { fn = &fv; return nullptr; }
            for (auto &[n, t] : sp->bindings) if (n == name) return t;
        }
        return nullptr;
    }

    // Substitutes generic parameter names in t using the current lexical
    // bindings; returns t itself when nothing changed. A `const T` keeps its
    // qualifier whatever T is bound to, and so does a `linear T`.
    TypeExpr *Subst(TypeExpr *t) {
        auto n = SubstRaw(t);
        if (t->cq && !n->cq) n = ast.ConstOf(n);
        return t->lq && !n->lq ? ast.LinearOf(n) : n;
    }

    TypeExpr *SubstRaw(TypeExpr *t) {
        switch (t->kind) {
            case TY_GENERIC: {
                // An exemplar's binding is the type it stands for wherever it
                // has got to, whatever a callee's own type variable of that
                // name is bound to.
                if (t->named->opaque) return t;
                if (!t->named->expansionerror.empty()) Error(t->line, string(t->named->expansionerror));
                auto b = LookupBindingOuter(t->named->name);
                if (!b) return t;  // Unknown name; ValidateType reports it.
                if (b->kind == TY_CONSTARG)
                    Error(t->line, cat("integer generic parameter ", t->named->name, " is a value, not a type"));
                if (!t->named->args.empty())
                    Error(t->line, cat("generic parameter ", t->named->name,
                                       " takes no type arguments"));
                if (t->named->varmode) {
                    if (b->kind != TY_ENUM)
                        Error(t->line, cat("variable mode (..) requires an ADT type, not ",
                                           TypeStr(b)));
                    if (b->enu->varmode) return b;
                    auto e = ast.EnumOf(b->enu->en, b->enu->args, true, t->line);
                    if (b->cq) e = ast.ConstOf(e);
                    return b->lq ? ast.LinearOf(e) : e;
                }
                return b;
            }
            case TY_STRUCT: {
                auto args = SubstArgs(t->struc->args);
                if (!args) return t;
                return ast.StructOf(t->struc->st, std::move(*args), t->line);
            }
            case TY_ENUM: {
                auto args = SubstArgs(t->enu->args);
                if (!args) return t;
                return ast.EnumOf(t->enu->en, std::move(*args), t->enu->varmode, t->line);
            }
            case TY_ARRAY: {
                auto sub = Subst(t->arr->sub);
                auto arg = t->arr->sizeparam.empty() ? nullptr : LookupBindingOuter(t->arr->sizeparam);
                if (!arg && sub == t->arr->sub) return t;
                auto n = ast.NewType(TY_ARRAY, t->line);
                n->arr = ast.NewDetail<TypeArray>();
                *n->arr = *t->arr;
                n->arr->sub = sub;
                if (arg) {
                    if (arg->kind != TY_CONSTARG)
                        Error(t->arr->sizeexpr, cat(t->arr->sizeparam, " is not an integer generic argument"));
                    // Never cache an instantiation's size in the shared declaration.
                    auto size = ast.New<IntLit>(t->arr->sizeexpr->line, arg->constarg);
                    size->fixedtype = ast.inttypes[IS_I64];
                    n->arr->sizeexpr = size;
                    n->arr->size = arg->constarg;
                    n->arr->sizeparam = {};
                }
                return n;
            }
            case TY_SLICE: {
                auto sub = Subst(t->sub);
                if (sub == t->sub) return t;
                auto n = ast.SliceOf(sub, t->line);
                n->cq = t->cq;
                n->lq = t->lq;
                return n;
            }
            case TY_REF: {
                auto sub = Subst(t->ref->sub);
                if (sub == t->ref->sub && sub->kind != TY_REF) return t;
                // There are no references to references (§3.8): `T?` of a
                // reference makes that reference nullable, as `X&?` does,
                // and `T&` is the reference itself, as `&` of a location
                // holding one gives the stored one, loaded if relative.
                if (sub->kind == TY_REF && t->ref->lenstorage < 0) {
                    if (!t->ref->optional) return LoadType(sub);
                    if (sub->ref->optional) return sub;
                    auto n = ast.NewType(TY_REF, t->line);
                    n->ref = ast.NewDetail<TypeRef>();
                    *n->ref = *sub->ref;
                    n->ref->optional = true;
                    n->cq = sub->cq;
                    n->lq = sub->lq;
                    return n;
                }
                auto n = ast.NewType(TY_REF, t->line);
                n->ref = ast.NewDetail<TypeRef>();
                *n->ref = *t->ref;
                n->ref->sub = sub;
                n->cq = t->cq;
                n->lq = t->lq;
                return n;
            }
            case TY_VARIANT: {
                auto adt = Subst(t->var->adt);
                // A type parameter nothing binds yet is judged at an
                // instantiation, which binds it (§7.1).
                if (adt == t->var->adt && (t->var->variant || adt->kind != TY_ENUM)) return t;
                if (adt->kind != TY_ENUM)
                    Error(t->line, cat("variant type of non-ADT type ", TypeStr(adt)));
                auto name = t->var->name;
                auto found = adt->enu->en->FindVariant(name);
                if (!found) {
                    if (adt->enu->en->broken) throw Abandoned {};
                    Error(t->line, cat("enum ", adt->enu->en->name, " has no variant named ", name));
                }
                return ast.VariantOf(adt, name, found, t->line);
            }
            case TY_FN: {
                auto args = SubstArgs(t->fn->args), rets = SubstArgs(t->fn->rets);
                if (!args && !rets) return t;
                auto n = ast.NewType(TY_FN, t->line);
                n->fn = ast.NewDetail<TypeFn>();
                *n->fn = *t->fn;
                if (args) n->fn->args = std::move(*args);
                if (rets) n->fn->rets = std::move(*rets);
                return n;
            }
            default: return t;
        }
    }

    optional<vector<TypeExpr *>> SubstArgs(const vector<TypeExpr *> &args) {
        optional<vector<TypeExpr *>> out;
        for (size_t i = 0; i < args.size(); i++) {
            auto s = Subst(args[i]);
            if (s == args[i]) continue;
            if (!out) out.emplace(args);
            (*out)[i] = s;
        }
        return out;
    }

    // ------------------------------------------------------------------
    // Struct/enum instantiation, size classes (§1.1), and placement rules
    // (§3.4). Field types are substituted with the instance's own bindings
    // only (bindonly), so a stray name in a declaration errors cleanly.

    vector<pair<string_view, TypeExpr *>> *extrabindings = nullptr;
    bool bindonly = false;
    // While unifying a call's parameter types, the callee's own generics must
    // stay unbound even when an enclosing function uses the same name (the
    // recursive-generic case).
    const vector<GenericParam> *ownexclude = nullptr;

    TypeExpr *LookupBindingOuter(string_view name);
    void BindGenerics(vector<GenericParam> &generics, vector<TypeExpr *> &args, string_view what,
                      string_view name, Line l, vector<pair<string_view, TypeExpr *>> &out);

    // Runs f with only the given bindings visible to Subst; an error in f
    // leaves them as they were too, for the root checked next (CheckRoot).
    template<typename F> void WithBindings(vector<pair<string_view, TypeExpr *>> &b, F f) {
        Saved<decltype(extrabindings)> bindings(extrabindings, &b);
        FlagScope only(bindonly, true);
        f();
    }

    StructInst *GetStructInst(TypeExpr *t);
    EnumInst *GetEnumInst(TypeExpr *t);
    void BuildVariant(EnumInst *inst, size_t vi);
    void AddFieldFacts(StructInst *inst, int i);
    void AddFieldFacts(EnumInst *inst, size_t vi, int i);
    void CheckLinearHolder(StructInst *inst);
    void CheckResizableSelfRel(EnumInst *inst);
    bool MayRecurse(TypeExpr *t);
    void LimitNestedInsts(TypeExpr *t);
    // The field runs of a nominal type (ast.h FieldRun), instantiating it
    // as needed; empty for every other kind.
    span<const FieldRun> FieldRuns(TypeExpr *t);
    // Whether `f` holds of some field type of t, pads skipped, and the same
    // for each of them; instantiating t as FieldRuns does.
    template<typename F> bool AnyField(TypeExpr *t, F f) { return AnyFieldOf(FieldRuns(t), f); }
    template<typename F> void EachField(TypeExpr *t, F f) { EachFieldOf(FieldRuns(t), f); }
    // A default is checked where it runs, in a frame of its own (§3.2,
    // §7.1): it names what its declaration would at the top level, with
    // `env`'s type bindings, and none of the locals of the code it runs in,
    // whose values stay live and whose effects it shares. A parameter's
    // default gives the call it is part of as `callline`; a field default's
    // frame names none and is part of the construction's frame (JoinCycle).
    struct DefaultScope {
        TypeCheck &tc;
        DefaultScope(TypeCheck &t, FnSpec *env, Line callline);
        ~DefaultScope() { tc.frames.pop_back(); }
    };
    // The frames of the defaults the code checked now runs in, innermost
    // first: each default's, then that of the construction or call it runs
    // for; from the body of a function value or nested function, the frame
    // it was written in; up to the body of a top-level function. Each check
    // of a default checks anew the defaults of the constructions and calls
    // in it, and the functions and blocks written in it, so taking a default
    // of this chain again would be checked without end, as it would run
    // (§3.2, §7.1). Through a top-level function's body it is a recursion,
    // which the cache of specializations and their bound (MAXNESTEDSPECS)
    // keep finite (§7.8).
    template<typename F> void EachDefaultInPlace(F f) {
        for (auto i = (int)frames.size() - 1; i > 0;) {
            auto &fr = frames[i];
            if (fr.isdefault) {
                f(fr);
                i--;
            } else if (fr.lexframe >= 0) i = min(fr.lexframe, i - 1);
            else break;
        }
    }
    Val CheckDefaultInit(Node *&n, TypeExpr *ft, TypeExpr *owner, const StructLit *sl,
                         const Field &field);
    Call *DefaultCall(TypeExpr *t, Line line);
    // The default of a fixed-size element, built per element.
    Node *DefaultElem(TypeExpr *t, Line line) {
        if (IsIndexOpt(t)) return ast.New<NullLit>(line);
        return DefaultCall(t, line);
    }
    Node *DefaultValue(TypeExpr *t, Line line);
    SizeClass ClassOf(TypeExpr *t);
    bool IsFlat(TypeExpr *t);
    bool Reaches(TypeExpr *t, const function<bool(TypeExpr *)> &pred);
    bool HoldsIndexT(TypeExpr *t, bool growonly = false);
    bool HoldsPlainRef(TypeExpr *t);
    bool HoldsPlainRefWalk(TypeExpr *t);
    bool HasDefault(TypeExpr *t, string &why);
    vector<EnumInst *> defaulting;   // The enums HasDefault is asked about, outermost first.

    // Linear values (§5.5). A type holds an obligation
    // where it is `linear` or holds a `linear` value by value; a slot of such a
    // type can be emptied where every `linear` value in it is an optional
    // reference or a slice, whose null or empty value holds nothing.
    bool HoldsLinear(TypeExpr *t);
    bool LinearEmptyable(TypeExpr *t);
    void ValidateLinear(TypeExpr *t, Line l, int pos);
    void ValidateLinearField(TypeExpr *ft, const Field &f, string_view owner, Line l, bool root);

    // Serialization (spec §12): what to_bytes will write
    // out, and the stricter question of what from_bytes can verify its way
    // back to. Both walk the element type; `why` explains a refusal.
    bool ImageSafe(TypeExpr *t, string &why);
    bool VerifiableElem(TypeExpr *t, TypeExpr *elem, string &why);
    bool HoldsRelRef(TypeExpr *t);

    // Is this a type an uninitialized `var x: T;` may have: fixed-size, so a
    // later whole-value assignment fully constructs it.
    bool UninitOK(TypeExpr *t) { return ClassOf(t) == SC_FIXED; }
    bool SafeUninitAccess(TypeExpr *t);

    // Locals filled in place (typecheck_fill.h). `fillused` is set by the first
    // one declared: a program without any pays a test per path.
    bool fillused = false;
    static Ident *PathStart(Node *n);
    bool FilledInPlace(TypeExpr *t);
    bool FillIndex(Node *n, FillSlots &s);
    TypeExpr *FillPath(Node *n, Fill &f, Ident *&root, bool &exact);
    static bool CountsBy(const FillSlots &s, const FillLoop &l);
    static int64_t SpanLoop(FillSlots &s, const FillLoop &l);
    bool FillWithin(FillSlots a, const FillSlots &b);
    bool IsFilled(const vector<Fill> &fills, const Fill &f);
    bool AddFill(vector<Fill> &fills, Fill f);
    void NoteFill(Fill f);
    void NoteFillWrite(Node *n);
    Ident *FilledRoot(Node *n);
    bool AwaitFill(const FillNeed &need, size_t loops);
    bool FilledEarlier(const Fill &read, const FillLoop &l, const vector<Fill> &each);
    void BeginFillLoop(ForLoop *x);
    void EndFillLoop(Scope &sc);
    vector<Fill> JoinFills(const FlowState &a, const FlowState &b);
    [[noreturn]] void NotFilled(VarDef *vd, Node *at);

    // ------------------------------------------------------------------
    // `var out = [];` (§4.2): a grow-only array whose element type is still
    // to be learned. The placeholder element is a private void type, so the
    // pending array is recognizable by kind alone; the first push, append or
    // assignment into the variable overwrites it in place, which completes the
    // type everywhere it was already recorded (the VarDef, every Ident
    // checked so far, the literal itself), since all of them share the one
    // TypeExpr object.

    TypeExpr *PendingArray(Line l);
    bool IsPendingArray(TypeExpr *t);
    static bool IsUntypedEmptyArray(const TypeExpr *t);
    void NoUntypedEmptyArray(const Val &v, Node *at, string_view use);
    TypeExpr *PendingElemFrom(const Val &av, Node *at);
    TypeExpr *PendingElemFromSeq(const Val &av, Node *at);
    void CompletePending(TypeExpr *arrt, TypeExpr *elem, Line l);
    // The pending arrays of `reusable` declarations, by the pool each is the
    // type of: whatever completes one gives a pool its element (§5.4).
    map<TypeExpr *, VarDef *> pendingpools;
    void RequireComplete(TypeExpr *t, Line l);
    void CheckArrayInferred(VarDef *v) {
        if (IsPendingArray(v->type))
            Error(v->line, cat("the element type of ", v->name, " was never determined: "
                               "nothing was pushed or appended into it, and no array was assigned to it"));
    }
    void ValidateType(TypeExpr *t, Line l, int pos);

    // A reference or slice only refers to its pointee, so building a struct
    // or enum instance leaves its fields' pointees until the outermost
    // instance being built is done: an instance still being built is then
    // always one the type at hand contains by value (§3.4), never one a
    // reference leads back to, as `enum L { Nil, Cons { next: L? } }` does.
    int typesbuilding = 0;
    // The types whose instances led to the one being built, outermost
    // first: those being built, and for a pointee that waited, the ones that
    // were when it was met (LimitNestedInsts).
    vector<TypeExpr *> typechain;
    struct LaterPointee { TypeExpr *t; Line l; vector<TypeExpr *> chain; };
    vector<LaterPointee> laterpointees;
    // The build of instances that may lead back to themselves by value
    // (MayRecurse), from the outermost of them: how many are open, the arrays
    // met whose elements wait until it is done, and the instances whose facts
    // do (EndRecursiveBuild).
    struct RecursiveBuild {
        int building = 0;
        vector<LaterPointee> elems;
        vector<StructInst *> structs;
        vector<EnumInst *> enums;
    } recursing;
    void BeginTypeBuild() { typesbuilding++; }
    void EndTypeBuild();
    void EndRecursiveBuild();
    bool Unfinished(TypeExpr *t);
    bool ZeroEnds(TypeExpr *t, string &why);
    void ValuesEnd();
    void HeldDirectly();
    void ValidatePointee(TypeExpr *t, Line l);
    void NoFixedLinearElems(TypeExpr *t, Line l);

    // ------------------------------------------------------------------
    // Scopes, variables, and flow state (definite assignment + optional
    // narrowing, merged at control-flow joins).

    void PushScope(int kind, Node *node = nullptr);
    void PopScope();

    int CurDepth() { return (int)scopes.size(); }
    static int Depth(const VarDef *v) { return RootDepth(v); }
    // One variable's own storage, as a value rooted there exactly.
    static Roots RootsOf(VarDef *v) {
        Roots r;
        r.Set(v, true);
        return r;
    }

    // The storage of a temporary made here (a call's result, a literal): it
    // lasts until the statement being checked ends, or the block whose tail
    // value this is, so its depth is one past the current scope. It
    // outlives the variables of the scopes that statement opens -- a `for`
    // body over it, say -- and not the ones the statement itself declares
    // (§9.2).
    VarDef *TempRoot() {
        auto t = ast.NewVarDef();
        t->name = "<temporary>";
        t->istemp = true;
        t->depth = CurDepth() + 1;
        return t;
    }
    static bool IsTemp(VarDef *v) { return v && v->istemp; }

    // The root of the reference a variable holds -- one class root for a
    // parameter, else the innermost of its binding's; a null-initialized
    // optional has no commitment yet and reads as the temp sentinel, which no
    // store outlives (conservative).
    VarDef *RefRootOf(VarDef *vd) { return vd->refrootknown ? vd->ref.Root() : temproot; }
    // Every root the reference a variable holds may have (§9.2): none yet
    // where it is unbound in a discovery pass of a loop (RefProvOf), and
    // for a global `var` in a function's body all it can be given
    // (GlobalVarRead).
    Roots RefRootsOf(VarDef *vd) {
        if (BoundAnywhere(vd) && CurRealFrame().spec) return GlobalVarRead(vd);
        if (vd->refrootknown) return vd->ref;
        Roots r;
        if (UnboundIsBottom()) r.SetUnknown();
        else r.Set(temproot, false);
        return r;
    }

    bool ContainsGrowShrink(TypeExpr *t);
    TypeExpr *ResizableArrayIn(TypeExpr *t);
    bool IsGrowShrinkRoot(VarDef *r);
    bool GrowShrinkCanHold(VarDef *r, TypeExpr *of);
    bool BoundReachesGrowShrink(VarDef *r, TypeExpr *of, bool byteview);
    bool IntoGrowShrink(const Prov &v, VarDef *root, TypeExpr *t, bool holder);
    VarDef *GrowShrinkTaint(const Prov &p, TypeExpr *t, bool *reach = nullptr);
    VarDef *StoredIntoGrowShrink(const Val &v, const Roots &roots, TypeExpr *t, bool holder,
                                 bool *reach);
    string NeverStoredError(VarDef *root, bool may, bool reach);
    string ReachedThroughStr(VarDef *root);
    bool CycleStorable(VarDef *r);
    bool CycleStorable(const Roots &r);
    bool MayBeViewed(VarDef *r);
    bool Viewable(TypeExpr *t);
    void GrowShrinkElems(TypeExpr *t, vector<TypeExpr *> &out);
    bool GrowShrinkContains(TypeExpr *t, TypeExpr *of);
    bool RefMayPointInto(VarDef *v, VarDef *root, bool growonly = false,
                         TypeExpr *bound = nullptr);
    bool ClassReadMayPointInto(VarDef *cls, VarDef *root, TypeExpr *bound,
                               bool inplace = false);
    // A reference to a whole resizable value leads into the array: a
    // rendering walking in place follows it, and so may the right-hand side
    // of a whole assignment, which runs while the array is rebuilt (§4.4),
    // through a variable it takes a reference out of (ExposedLater). The
    // shrink scans otherwise take one for the path to the array, which a
    // shrink leaves valid (CanHoldViewInto).
    bool pathslive = false;
    struct PathsScope {
        TypeCheck &tc;
        bool saved;
        PathsScope(TypeCheck &t, bool on) : tc(t), saved(t.pathslive) { tc.pathslive = saved || on; }
        ~PathsScope() { tc.pathslive = saved; }
    };
    // Where paths are followed, one to a root struct leads into the arrays
    // of its fields, whose storage is not part of any value (§3.4): whether
    // a reference to a `pt` is one to a struct that arr may be a field of.
    bool PathToOwner(TypeExpr *pt, VarDef *arr) {
        return pathslive && arr->componentbase && TypeEq(ast.PlainOf(pt), arr->componentbase);
    }
    // A parameter's class whose grow-only shrink is being scanned, and the
    // type of the array the shrink frees as the callee's record or the
    // receiver gives it: a class root has no type of its own (ShrunkType).
    VarDef *shrunkclass = nullptr;
    TypeExpr *shrunkclasstype = nullptr;
    // The type of the storage whose elements a grow-only shrink at root
    // frees: the bound's where root only bounds it, else root's own, or the
    // one given for the class being scanned; null where nothing says, which
    // lets any pointee in.
    TypeExpr *ShrunkType(VarDef *root, TypeExpr *bound) {
        if (bound) return bound;
        if (root->type) return LoadType(root->type);
        return root == shrunkclass ? shrunkclasstype : nullptr;
    }
    // The shrink being scanned is a whole assignment's, whose right-hand
    // side is the rest of its statement (CheckAssignedValue, ExposedLater).
    bool rebuilding = false;
    bool ExposedLater(VarDef *v);
    bool CanHoldViewInto(TypeExpr *t, TypeExpr *arr);
    bool RefMayRetarget(VarDef *v, VarDef *root);
    bool SlotReadable(TypeExpr *t);
    bool HeldRefsMayPointInto(VarDef *v, const Prov &p, TypeExpr *t, VarDef *root,
                              TypeExpr *bound, bool growonly);
    Prov SlotView(const Prov &p, TypeExpr *slice);
    void BindProv(VarDef *vd, const Prov &p);
    void BindRefProvenance(VarDef *vd, const Val &v);
    bool BoundAnywhere(VarDef *vd);
    Prov GlobalVarRead(VarDef *vd);
    Prov RefProvOf(VarDef *vd);
    VarDef *ResetLocal(VarDef *previous);
    VarDef *RootComponent(VarDef *owner, TypeExpr *t, int field);
    // Root metadata has no packed value layout, but an owner whose fields
    // are all fixed needs no dynamic storage across a recursive call.
    bool NeedsCycleStack(TypeExpr *t) {
        return ClassOf(t) == SC_ROOT
                   ? AnyField(t, [&](TypeExpr *ft) { return ClassOf(ft) != SC_FIXED; })
                   : ClassOf(t) != SC_FIXED;
    }
    Roots ProjectRoots(const Roots &parents, TypeExpr *t, int field);
    void StepIntoField(Prov &p, TypeExpr *t, int field);
    bool DifferentComponents(VarDef *a, bool within_a, VarDef *b, bool within_b) {
        return within_a && within_b && a && b && a->componentbase && b->componentbase &&
               a->componentfield != b->componentfield && TypeEq(a->componentbase, b->componentbase);
    }
    // Whether the storage v names exactly is in no root struct of type t: a
    // field of another root type, or a variable that is no root struct. A
    // root struct is never part of another value (§3.4).
    bool OutsideRootType(VarDef *v, TypeExpr *t) {
        if (!t) return false;
        if (v->componentbase) return !TypeEq(v->componentbase, t);
        return v->type && !IsRefOrSlice(v->type) && ClassOf(LoadType(v->type)) != SC_ROOT;
    }
    bool ProjectedFrom(VarDef *root, VarDef *base) {
        for (auto r = root; r; r = r->componentowner) if (r == base) return true;
        return false;
    }
    // The class parameter p of spec stands for: null for static data, and
    // where the entry call passed it nowhere, which makes its places the
    // back edges' (FnRecord::given) and none of them the parameter's own.
    static VarDef *ParamClass(FnSpec *spec, size_t p) {
        return p < spec->roots.size() && spec->roots[p].unknown ? nullptr
                                                                 : spec->params[p]->ref.Root();
    }
    int ClassParam(FnSpec *spec, VarDef *root, bool &view);
    Roots ProjectClass(VarDef *root, VarDef *base, const Roots &args);
    Roots MapClass(FnSpec *spec, VarDef *root, const vector<Val> &args);
    VarDef *NewVar(string_view name, TypeExpr *type, Line l, bool isvar,
                   VarDef *previous = nullptr);
    VarDef *LookupVar(string_view name, string_view ns, Node *use = nullptr);
    const char *ScopeNameKind(string_view name);

    // The variables the body frame fi checks can name outside its own
    // scopes, innermost first: a nested function's are those in scope where
    // it is declared, a function value's those of the frame it is written
    // in as they are at the call it is written at, then those that frame
    // names outside its own. The walk stops when f returns true, and
    // returns whether it did.
    template <typename F> bool ForOuterVars(int fi, F f) {
        for (;;) {
            auto &fr = frames[fi];
            if (fr.decl) {
                for (auto v : fr.decl->vars) if (f(v)) return true;
                return false;
            }
            auto p = fr.lexframe;
            if (p < 0) return false;
            for (auto i = frames[p + 1].varbase - 1; i >= frames[p].varbase; i--)
                if (f(vars[i])) return true;
            fi = p;
        }
    }

    // The same for the nested functions it can call, in the order a name
    // resolves to them, each with the environment and scope it is declared
    // in.
    template <typename F> bool ForOuterFns(int fi, F f) {
        for (;;) {
            auto &fr = frames[fi];
            if (fr.decl) {
                for (auto &o : fr.decl->fns) if (f(o)) return true;
                return false;
            }
            auto p = fr.lexframe;
            if (p < 0) return false;
            auto sb0 = frames[p].scopebase, sb1 = frames[p + 1].scopebase;
            if (sb0 < sb1) {
                auto lo = scopes[sb0].fnbase;
                auto hi = sb1 < (int)scopes.size() ? scopes[sb1].fnbase : (int)localfns.size();
                for (auto i = hi - 1; i >= lo; i--) {
                    auto [si, sf] = localfns[i];
                    if (f(OuterFn { sf, frames[p].lexspec, scopes[si].serial, i })) return true;
                }
            }
            fi = p;
        }
    }

    bool InScope(VarDef *v, int idx) { return idx < (int)vars.size() && vars[idx] == v; }
    void DeclareLocalFn(FnDecl *fd);
    int FrameOfSpec(FnSpec *sp);
    int LexFrame(FnSpec *env);
    int LexFrame(FnSpec *env, SFunction *sf);
    int LexFrame(const FnValBind &fb);
    int FrameOfScope(int s);
    bool NamesFrame(int fi, int target);
    FnSpec *NamedSpec(FnSpec *env);
    bool LookupLocalFn(string_view name);

    FlowState SaveFlow();
    void RestoreFlow(const FlowState &f);
    // Where the check of a node begins: the flow there, and how many linear
    // values nothing had taken yet (BodyState::linearfresh). A node checked more
    // than once -- a call's arguments, for their types and then against
    // their parameters -- is checked from where it began each time
    // (RewindFlow), so that what its checks do to the flow is done once:
    // assigning a `let` and consuming a linear value are not things a second
    // check can do again. What a check learns that is no flow -- types,
    // roots, the growths logged -- stays.
    struct FlowMark {
        FlowState flow;
        size_t fresh = 0;
    };
    FlowMark MarkFlow();
    void RewindFlow(const FlowMark &m);
    // Checks a node again whose first check began at `pre`, leaving the flow
    // as it is now: what the node does to it, its first check did.
    template<typename F> void Recheck(const FlowMark &pre, F check) {
        auto after = SaveFlow();
        auto &f = cur.linearfresh;
        vector<Node *> since(f.begin() + (ptrdiff_t)std::min(pre.fresh, f.size()), f.end());
        RewindFlow(pre);
        check();
        RestoreFlow(after);
        f.resize(std::min(pre.fresh, f.size()));
        f.insert(f.end(), since.begin(), since.end());
    }
    // Checks n only to learn what it is, ahead of the check that takes its
    // value, which finds the flow as it is here.
    Val Probe(Node *n) {
        auto pre = MarkFlow();
        auto v = CheckV(n, nullptr);
        RewindFlow(pre);
        return v;
    }
    // Whether checking n may do anything to the flow: an expression of
    // names, literals, fields, elements and operators does nothing to it,
    // and anything else -- a call, a control construct, a literal that may
    // take a linear value over -- may.
    static bool MayAffectFlow(const Node *n) {
        if (!n) return false;
        switch (n->nkind) {
            case NK_IntLit: case NK_FltLit: case NK_BoolLit: case NK_StrLit: case NK_NullLit:
            case NK_Ident: case NK_SelfRef:
                return false;
            case NK_Unary: return MayAffectFlow(((const Unary *)n)->child);
            case NK_AsCast: return MayAffectFlow(((const AsCast *)n)->child);
            case NK_Dot: return MayAffectFlow(((const Dot *)n)->obj);
            case NK_Binary:
                return MayAffectFlow(((const Binary *)n)->left) ||
                       MayAffectFlow(((const Binary *)n)->right);
            case NK_Index:
                return MayAffectFlow(((const Index *)n)->obj) ||
                       MayAffectFlow(((const Index *)n)->idx);
            case NK_SliceExpr: {
                auto s = (const SliceExpr *)n;
                return MayAffectFlow(s->obj) || MayAffectFlow(s->lo) || MayAffectFlow(s->hi);
            }
            default: return true;
        }
    }
    // The frames whose variables code in frame fi can name, ascending: it,
    // the ones it is lexically nested in, the global initializers', and
    // those the function values bound in `spec`, or in the specialization
    // of any of those frames, were written in (which calling one reaches).
    small_vector<int, 8> NamedFrames(int fi, FnSpec *spec);
    // The variables of those frames, in vars order.
    template<typename F> void EachNamedVar(int fi, FnSpec *spec, F f) {
        for (auto k : NamedFrames(fi, spec)) {
            auto end = k + 1 < (int)frames.size() ? frames[k + 1].varbase : (int)vars.size();
            for (auto i = frames[k].varbase; i < end; i++) f(i);
        }
    }
    void MergeFlow(const FlowState &a, const FlowState &b);
    void NarrowCond(Node *cond, bool sense, bool linearonly = false);
    // vd, an optional index known not to be null, is an index until it is
    // assigned (§3.11). That holds of a local no writable reference names:
    // a write through one, or by a call to a global, is not followed.
    void NarrowIndex(VarDef *vd, Line at) {
        auto t = vd->type;
        if (!t || !IsIndexOpt(t) || vd->narrowed || vd->isglobal || vd->refwrite) return;
        SetNarrowed(vd, ast.IndexTypeOf(t->intstorage, t->ix->arr, false, at));
    }

    void KillNarrow(VarDef *vd) {
        vd->narrowed = nullptr;
        NoteDeferUnnarrow(vd);
    }
    // While a defer body is checked, the variables it may un-narrow
    // (CheckDefer): an assignment, a rebind, a take, a replace, or a callee
    // that rebinds a global.
    set<VarDef *> *deferunnarrows = nullptr;
    void NoteDeferUnnarrow(VarDef *vd) {
        if (deferunnarrows) deferunnarrows->insert(vd);
    }
    // While a defer body is checked, the linear variables it consumes,
    // takes, replaces or assigns whole (CheckDefer).
    set<VarDef *> *deferlinear = nullptr;
    void NoteDeferLinear(VarDef *vd) {
        if (deferlinear) deferlinear->insert(vd);
    }
    void RunDeferKills(int fromscope);
    // vd, about to be narrowed, joins narrowedglobals if it is a global.
    void NoteNarrowed(VarDef *vd) {
        if (!vd->isglobal) return;
        auto it = std::lower_bound(narrowedglobals.begin(), narrowedglobals.end(), vd,
                                   [](VarDef *a, VarDef *b) { return a->globalindex < b->globalindex; });
        if (it == narrowedglobals.end() || *it != vd) narrowedglobals.insert(it, vd);
    }
    // The one way a variable is narrowed, so a global never escapes the
    // snapshots; restoring a saved narrowing or clearing one writes narrowed
    // directly.
    void SetNarrowed(VarDef *vd, TypeExpr *t) {
        NoteNarrowed(vd);
        vd->narrowed = t;
    }
    // The join of two states over the variables in scope, without changing
    // the live checker state: a fact holds iff it
    // holds in every reachable one, and a variable may be assigned iff it
    // may be in any.
    FlowState JoinFlow(const FlowState &a, const FlowState &b);
    bool SameFlow(const FlowState &a, const FlowState &b);

    void ApplyCalleeRebinds(FnSpec *spec);
    // What a body reads of the variables outside its activation
    // (FnSpec::envreads): noted where the body first names one, and where a
    // callee it calls read one, and compared at every later call; and where
    // its check leaves them (FnSpec::envexits), which a call reusing it
    // leaves them as too.
    static EnvRead EnvReadOf(VarDef *vd);
    static bool EnvIs(const VarDef *vd, const EnvRead &r);
    void NoteEnvRead(VarDef *vd);
    void JoinOpenStores(VarDef *vd);
    void JoinScannedStores();
    vector<OpenArg> OpenArgsOf(const vector<Val> &args);
    void KeepOpenArgs(FnSpec *spec, const vector<Val> &args);
    // What a value stored in an open call is, as the frame `home` around that
    // call names it (MapOpenValue).
    struct OpenValue {
        Roots roots;
        bool byteview = false;
        bool freshview = false;
        // The storage whose contents were followed so far, and the values
        // mapped at each frame: each once, as the arguments of many calls
        // may lead to the same.
        set<VarDef *> followed;
        vector<pair<RootAlt, int>> mapped;
    };
    void MapOpenValue(RootAlt a, int fi, int home, OpenValue &out);
    // A place a store in an open call went to, as the frame around it names
    // it: the fields of root structs `path` leads through, from `root` on.
    struct OpenPlace {
        VarDef *root = nullptr;
        bool exact = false;
        vector<VarDef *> path;
        bool operator==(const OpenPlace &) const = default;
    };
    vector<OpenPlace> MapOpenPlace(const StoreEvent &e, int fi, int home);
    // The records JoinOpenStores is bringing up to date, outermost first;
    // whether one of them read another as it stood so far; and whether any
    // grew.
    vector<VarDef *> joining;
    bool joinpartial = false;
    bool joingrew = false;
    void NoteCalleeEnvReads(FnSpec *callee);
    bool EnvUnchanged(const FnSpec *spec, set<VarDef *> &joined);
    void ShareCycleEnvReads(FnSpec *head);
    bool ShareCycleEffects(FnSpec *head);
    void RecordEnvExits(FnSpec *spec);
    void ReplayEnvExits(FnSpec *spec);
    // A body's caller finds the variables outside it assigned as all of the
    // body's exits agree, and maybe assigned where any may be (BodyExits):
    // its returns, the tail, a reachable end, and an exit of it that a
    // callee takes -- a function value's `return`, a `return from`. A
    // callee records such an exit (FnSpec::outerexits), which a call reusing
    // it takes again.
    void NoteExit(int tf, const OuterExit *added = nullptr);
    void ReplayOuterExits(FnSpec *spec);

    // A loop body is checked as many times as it takes for what it feeds
    // back to its head to settle (CheckLoopPasses): the roots its rebinds
    // give the variables declared outside it, the stores into their
    // contents (NoteFact), the narrowings and assignments its back edges
    // drop, and the assignments they may have made, which a `let` assigned
    // in the loop meets on the next pass (§4.4). Every pass but a settled
    // one is discovery: a reference variable read before any binding points
    // nowhere yet (RefProvOf), and every rule passes such a value by, as the
    // shrink scans pass the variable by; the pass after the last that
    // changed anything reads it as outside a loop would, and its errors
    // stand. A rule that errs where a value cannot point somewhere needs
    // every place the value may point, which a later pass can still add, so
    // it leaves its verdict to that pass (VerdictDeferred).
    struct LoopPass {
        int scopeidx = 0;          // The loop's scope.
        size_t firstbase = 0;      // storeevents.size() when the loop's first pass began.
        size_t eventbase = 0;      // The same for this pass.
        bool settled = false;
        bool changed = false;      // A fact fed back to this loop's head changed.
        bool sawunbound = false;   // A variable was read before any binding.
        bool deferred = false;     // A rule waits for the settled pass.
    };
    bool InDiscovery() {
        for (auto &lp : cur.looppasses) if (!lp.settled) return true;
        return false;
    }
    // A variable read before any binding: nowhere yet, in a discovery pass.
    bool UnboundIsBottom() {
        if (!InDiscovery()) return false;
        cur.looppasses.back().sawunbound = true;
        return true;
    }
    // A rule that errs where a value cannot point somewhere, in a discovery
    // pass: every loop still discovering runs a settled pass, which judges it.
    bool VerdictDeferred() {
        if (!InDiscovery()) return false;
        for (auto &lp : cur.looppasses) if (!lp.settled) lp.deferred = true;
        return true;
    }
    // A fact about vd that every loop it is declared outside of feeds back
    // to its head: the loops of the bodies this one was called from as much
    // as its own, since a nested function or a function value changes the
    // variables of the frames around it where its caller's loop reaches it.
    // A recursive cycle's round feeds it back to the next round the same
    // way, where vd lies outside the cycle's activations (CycleRound).
    // `floor`: only the loops and rounds from that scope on, those of the
    // activation a class root names (ActivationFloor).
    void NoteFact(const VarDef *vd, int floor = 0) {
        auto mark = [&](BodyState &b) {
            for (auto &lp : b.looppasses)
                if (Depth(vd) <= lp.scopeidx && lp.scopeidx >= floor) lp.changed = true;
        };
        mark(cur);
        for (auto b : outerbodies) mark(*b);
        for (auto &r : cyclerounds)
            if (Depth(vd) <= r.scopebase && r.scopebase >= floor) r.changed = true;
    }
    // Where the activation whose parameter's class `root` is begins: a store
    // of a value rooted there, into a variable outside that activation, is a
    // fact for its own loops and rounds; its callers learn it at the call,
    // which maps the class onto the arguments (ApplyCalleeStores). 0 for any
    // other root.
    int ActivationFloor(VarDef *root) {
        if (!IsClassRoot(root)) return 0;
        while (root->componentowner) root = root->componentowner;
        for (auto fi = (int)frames.size() - 1; fi >= 0; fi--) {
            auto &f = frames[fi];
            if (f.isfunval || !f.spec) continue;
            auto &crs = f.spec->classroots;
            if (find(crs.begin(), crs.end(), root) != crs.end()) return f.scopebase;
        }
        return 0;
    }
    // A body being checked (CheckSpecBody), innermost last: the scopes
    // outside its activation, and whether a fact about a variable declared
    // in them changed during its latest round. Such a variable is the same
    // one at every level of a recursion, so a round that gave it a root may
    // have read it at the next level without that root.
    struct CycleRound {
        int scopebase = 0;
        bool changed = false;
    };
    vector<CycleRound> cyclerounds;
    // The store events a holder still carries: all of them, but for one
    // declared inside a loop only its current pass's, an earlier pass's
    // being a previous iteration's, whose value died with it (a copy made
    // then still leads to them, HolderMayPointInto's src).
    size_t LiveEventBase(const VarDef *holder) {
        for (auto i = cur.looppasses.size(); i-- > 0;)
            if (Depth(holder) > cur.looppasses[i].scopeidx) return cur.looppasses[i].eventbase;
        return 0;
    }
    // Whether the store event at index i was recorded by an earlier pass of
    // an enclosing loop: the next iteration reaches it.
    bool CarriedEvent(size_t i) {
        for (auto &lp : cur.looppasses) if (lp.firstbase <= i && i < lp.eventbase) return true;
        return false;
    }

    // ------------------------------------------------------------------
    // Small type constructors and views.

    TypeExpr *NarrowedRef(TypeExpr *t, Line l);
    TypeExpr *GrowU8Array(Line l);

    TypeExpr *LoadType(TypeExpr *t);
    bool LoadedTypeEq(TypeExpr *t, TypeExpr *of);
    TypeExpr *ValueType(TypeExpr *t);
    TypeExpr *DeclType(TypeExpr *t, TypeExpr *s);
    static bool ImplicitInt(IntStorage from, IntStorage to);
    Val CheckIntAny(Node *n);
    bool HasRelRefT(TypeExpr *t, bool inpool = false);
    enum RelRefUse { RRU_COPY, RRU_TEMP_READ };
    bool BuiltWhereReceived(Node *n, size_t result, RelRefUse use, TypeExpr *dest = nullptr);
    void NoRelRefCopy(Node *n, TypeExpr *t, size_t result = 0, const VarDecl *bind = nullptr,
                      const Val *src = nullptr);
    void NoRelRefTempRead(Node *base, TypeExpr *t, TypeExpr *member);
    void NoRelRefTempRead(Node *n, const Val &v) {
        if (!v.lvalue && !v.pointee) NoRelRefTempRead(n, v.type, v.type);
    }
    // The single value a return or a body's tail is checking (CheckReturn,
    // CheckSpecBody), which a named result may be (AllowNamedResult).
    Node *retvalnode = nullptr;
    struct RetValScope {
        TypeCheck &tc;
        Node *saved;
        RetValScope(TypeCheck &t, Node *n) : tc(t), saved(t.retvalnode) { tc.retvalnode = n; }
        ~RetValScope() { tc.retvalnode = saved; }
    };
    // A return of a local holding self-relative references, allowed as the
    // body's named result, which only the whole body says it is
    // (CheckNamedResultUses).
    struct NamedResultUse {
        FnSpec *spec;
        Node *at;
        VarDef *var;
    };
    vector<NamedResultUse> namedresultuses;
    bool AllowNamedResult(Ident *id, TypeExpr *t);
    void CheckNamedResultUses(FnSpec *spec);
    VarDef *NamedResultOf(FnSpec *spec);
    void SelfRelPointees(TypeExpr *t, vector<TypeExpr *> &out);
    bool NamedResultKeepsLinks(TypeExpr *t);

    // ------------------------------------------------------------------
    // Pool-relative references (§3.9). `T&<u32 in pool>` names a global pool
    // at the declaration, so nothing has to be discovered per call site: the
    // base is that global's, everywhere.

    void ResolvePools();
    void ResolveIndexTypes();
    VarDef *NamedArrayComponent(VarDef *global, string_view name, Line line);
    void ValidateNamedComponents();
    // Identities exist before type instantiation, including a Node whose
    // fields refer to the items component of a slot_pool<Node> global.
    map<pair<VarDef *, string_view>, VarDef *> namedcomponents;
    void ValidateIndexType(TypeExpr *t);
    // The globals some index or bound type names: never shrunk (§3.11).
    set<VarDef *> indexarrays;

    // The globals some relative reference type measures offsets from. Empty
    // for a program without the feature, which is what keeps `RootArg::pool`
    // from splitting any specialization such a program would not have split.
    set<VarDef *> poolglobals;
    set<VarDef *> poolowners;   // Owners whose named components distinguish call-site roots.

    VarDef *PoolOf(VarDef *r);
    void ValidatePool(TypeExpr *t);

    // ------------------------------------------------------------------
    // Read-back roots (§9.5): what a reference or slice loaded out of a
    // container points into.
    //
    // The container names a scope the pointee outlives, not the storage that
    // owns it, so the checker re-derives the owner from the one thing it does
    // know about that scope: which variables in it can hold the pointee type
    // by value. A variable that only holds *references* to it cannot be its
    // owner. Where exactly one such candidate exists the read-back is that
    // variable, and rules that need identity (a relative-reference store,
    // §3.9) may use it; otherwise the candidates only bound the lifetime.
    // What a parameter's references lead to is the caller's storage, known
    // here only by the parameter's root, which is then a bound as well.

    template<typename F> bool StableTypeQuery(TypePairCache &cache, TypeExpr *t, TypeExpr *of,
                                              F walk);
    bool CanContain(TypeExpr *t, TypeExpr *of);
    bool CanContainWalk(TypeExpr *t, TypeExpr *of);
    bool MayHoldValueOf(TypeExpr *t, TypeExpr *of);
    bool LinksInto(TypeExpr *t, TypeExpr *in, TypeExpr *skip = nullptr);
    void NoLimitedLinkDrop(Node *n, TypeExpr *from, TypeExpr *to);
    bool MaySameType(TypeExpr *a, TypeExpr *b);
    void ReachedThroughRefs(TypeExpr *t, vector<TypeExpr *> &out);
    void ReachedThroughRefsWalk(TypeExpr *t, vector<TypeExpr *> &out);
    bool ReachesThroughRefs(TypeExpr *t, TypeExpr *of);
    void BoundReach(VarDef *r, vector<TypeExpr *> &out);
    TypeExpr *PointeeOf(TypeExpr *t);
    void LexicalVars(int fi, vector<bool> *seen, const function<void(VarDef *)> &f);
    void VisibleVars(const function<void(VarDef *)> &f);
    void ShrinkScanVars(const function<void(VarDef *)> &f);
    bool StaticCanContain(TypeExpr *of);
    // `slots`: the pointee is the slot a reference names, which may be a
    // slice variable's own.
    Roots RootCandidates(TypeExpr *of, int d, bool globalsonly, bool writable,
                         bool slots = false);

    bool TempContents(const Val &v, ReadBack &contents);
    // `inplace`: the read is made where it is checked, which a loop's passes
    // check again, so what a holder of the activation's holds so far is what
    // it holds there (ContentsReadBack).
    Roots ReadBackRoot(TypeExpr *rt, const Roots &container, bool byteview = false,
                       const ReadBack *contents = nullptr, bool slotread = false,
                       bool inplace = false);
    bool ContentsReadBack(VarDef *h, TypeExpr *of, Roots &out);
    bool HeldViewsAt(const RootAlt &at, TypeExpr *t, Roots &out);
    // A checked body serves later calls too, after a store to a global it
    // read. Across checks a global is identified by its declaration index
    // and a root struct's component by its path under that declaration.
    using GlobalViews = set<pair<int, string>>;
    GlobalViews &globalviews;
    bool hasbyteviews;
    void NoteByteViewIn(VarDef *v, bool store = true);
    void NoteByteViewAliases(const StoreEvent &e);
    bool ByteViewIn(VarDef *r);
    bool HoldsByteView(VarDef *r, TypeExpr *t);
    bool HoldsByteView(const Roots &at, TypeExpr *t);
    bool LoadsByteView(const Prov &p, TypeExpr *t) {
        return p.byteview || HoldsByteView(p, t);
    }
    bool LeadsToByteView(const Roots &at, TypeExpr *t);
    bool ReachesU8(TypeExpr *t);
    bool HasByteSlot(TypeExpr *t);
    string ReadBackWhy(const Roots &r);
    bool HoldsByValue(TypeExpr *t, TypeExpr *of, vector<TypeExpr *> &open);
    int ElemArrayPlaces(TypeExpr *t, TypeExpr *of);
    bool OneArrayOf(VarDef *r, TypeExpr *elem);
    void ArrayElemsReached(TypeExpr *t, vector<TypeExpr *> &out, vector<TypeExpr *> &open);
    void AppendArrayElemsReached(TypeExpr *t, vector<TypeExpr *> &out);
    bool RootedAtReceiver(const Val &rv, const Val &av, TypeExpr *elem);
    string LibraryParamArg(VarDef *root);
    void CheckRootedAtReceiver(Call *c, const char *op, const Val &rv, const Val &av, TypeExpr *elem,
                               const char *what, const char *sec);

    // ------------------------------------------------------------------
    // Lvalue paths: names, fields, elements, optionally through references.

    LVal CheckLValue(Node *n, const Assign *assign = nullptr);
    LVal LValueBase(Node *n, bool cmpview = false);
    void NoTemporaryLiteral(Node *n, TypeExpr *t);
    [[noreturn]] void OptionalDerefError(Node *receiver, Node *at);
    void DerefLValue(LVal &lv, Node *at);
    void RequireAssigned(VarDef *vd, Node *at, string_view use = {});
    void RequireIndexArray(TypeExpr *t, Node *at, string_view what);
    void SliceProvenance(LVal &lv, Node *at);
    void ReadBackLVal(LVal &lv, Node *at = nullptr);
    bool SlotLoadWritable(TypeExpr *t, bool path);
    Val ContainerRead(LVal lv, Node *at = nullptr);
    void CheckAccessorOwner(Node *at, TypeExpr *owner, TypeExpr *t, StructLit *lit = nullptr);
    void ResolveMemberLValue(LVal &lv, Dot *d);
    // Where a holder value's references point: what was derived for it, else
    // for a reference or slice its own roots, and for a by-value holder what
    // they bound (a temporary's outlive nothing). A value whose own type
    // holds no references holds nothing, where it stands for one that may:
    // a variant with no reference fields passed or stored as its enum.
    Roots ContentsOf(const Val &v) {
        if (v.holderset) return v.contents;
        if (v.type && !IsRefOrSlice(v.type) && !HoldsPlainRef(v.type)) return Roots {};
        return !v.type || IsRefOrSlice(v.type) ? v.AsRoots() : Bounds(v);
    }
    // Where something that `at`'s roots only bound points: what a holder
    // lying there holds, everything stored there outliving the storage, or
    // what a callee read out of storage its argument only bounds. How that
    // storage was reached says nothing of where this came from, so no
    // alternative keeps a container it was read out of (RootAlt::from,
    // classread).
    static Roots Bounds(const Roots &at) {
        Roots r = at;
        r.Weaken();
        for (auto &a : r.alts) a.from = nullptr;
        return r;
    }
    // The container whose stores say what a holder lying where `at` points
    // holds (Val::holderfrom): the one it lies in exactly, and none where it
    // may lie in any of several, or anywhere a root only bounds.
    static VarDef *HolderSource(const Roots &at) {
        return at.Exact() && !IsTemp(at.alts[0].root) ? at.alts[0].root : nullptr;
    }
    // What a holder lying where `at` points holds: where it lies in one local
    // holder exactly, no more than what was stored into that local, which its
    // record says (§9.5); anywhere else, whatever outlives the storage there,
    // with the containers it was read out of where `keepfrom` (Bounds). A
    // body nested in the holder's function reads it by this as by its name
    // (NoteEnvRead).
    Roots HeldAt(const Roots &at, bool keepfrom = false) {
        auto src = HolderSource(at);
        if (src && src->heldholder) src = src->heldholder;
        else if (!src || !src->type || src->isglobal || IsRefOrSlice(src->type)) src = nullptr;
        if (src) {
            NoteEnvRead(src);
            return src->contents;
        }
        if (!keepfrom) return Bounds(at);
        Roots r = at;
        r.Weaken();
        return r;
    }
    // As HeldAt, for a function that reaches everything lying where `at`
    // points: in a root struct each field, one of reference or slice type
    // too, has a record of its own (RootComponent), which the struct's does
    // not repeat, and which a nested body reads as it does the struct's.
    Roots HeldInAll(const Roots &at) {
        auto src = HolderSource(at);
        if (!src || !src->type || src->isglobal ||
            (IsRefOrSlice(src->type) && !src->componentowner))
            return HeldAt(at);
        Roots held;
        vector<VarDef *> work { src };
        while (!work.empty()) {
            auto v = work.back();
            work.pop_back();
            NoteEnvRead(v);
            held.Add(v->contents);
            for (auto c : v->components) if (c) work.push_back(c);
        }
        return held;
    }
    // A holder that lies in the storage a parameter's class stands for alone
    // (Val::holderfrom) holds views that storage holds: its contents there
    // are marked so (RootAlt::classread), which a merge, a literal and a
    // call's result keep where every value they join at that class has it
    // (Roots::Add, RetAltVal).
    void MarkClassCopy(Val &v) {
        if (!IsClassRoot(v.holderfrom)) return;
        for (auto &a : v.contents.alts)
            if (a.root == v.holderfrom) a.classread = true;
    }
    // A store of alternative a into holder x, which the store record says
    // came out of the storage of parameter class src alone or not
    // (StoreEvent::classread): x's contents grow by it, which a loop around
    // the store feeds back (NoteFact), a class of an activation's to that
    // activation's own loops and rounds (ActivationFloor). They keep the
    // mark where what x got at the class is one of the views its storage
    // holds (RootAlt::classread): a view read out of there, a holder holding
    // such views, or a copy of a holder that lay there alone. A later store
    // of anything else at the class takes the mark away, which the loop
    // feeds back as it does a new root (Roots::Add).
    void AddContents(VarDef *x, const RootAlt &a, bool classread, const VarDef *src) {
        auto held = a.classread || (classread && src == a.root);
        if (x->contents.Add({ a.root, a.exact, a.from, a.slotread, held }))
            NoteFact(x, ActivationFloor(a.root));
    }
    // A reference or slice variable's binding grown by the places `rv` may
    // point (Roots::Add), which a loop around the rebind feeds back as a
    // store into a holder is (AddContents): a place at a class of an
    // activation's to that activation's own loops and rounds, its callers
    // learning where it points at the call (ApplyCalleeStores). Returns
    // whether the binding changed.
    bool AddBinding(VarDef *vd, const Roots &rv) {
        auto changed = rv.unknown && !vd->ref.unknown;
        vd->ref.unknown = vd->ref.unknown || rv.unknown;
        auto floor = changed ? 0 : (int)scopes.size();
        for (auto &a : rv.alts) {
            if (!vd->ref.Add(a)) continue;
            changed = true;
            floor = min(floor, ActivationFloor(a.root));
        }
        if (changed) NoteFact(vd, floor);
        return changed;
    }
    // A container a store record may name as the source of what it stores
    // (StoreEvent::src), one whose stores say what it holds. A temporary was
    // filled by whatever made it, and a local reference or slice variable
    // holds what its binding says, which no store records: for those the
    // stored value's own roots bound it. A global one's bindings are on
    // record (NoteGlobalBinding), and the judgements take those or its type.
    static VarDef *StoreSource(VarDef *src) {
        if (!src || IsTemp(src)) return nullptr;
        if (src->type && IsRefOrSlice(src->type) && !src->isglobal) return nullptr;
        return src;
    }
    bool ShrinkMayFree(VarDef *root, TypeExpr *bound, bool growonly, TypeExpr *of,
                       bool byteview);
    bool ShrinkMayMove(VarDef *root, TypeExpr *bound, TypeExpr *t);
    void CheckHeldShrinks(Node *at, const string &op, VarDef *root,
                          const string &what, bool growonly, TypeExpr *bound = nullptr);

    // ------------------------------------------------------------------
    // Values: the per-node dispatch plus the implicit-conversion rules.

    // The raw per-node check: virtual dispatch; the value may still denote a
    // reference. Consumers go through CheckValue/CheckArg/Operand, which
    // apply reference transparency.
    Val CheckV(Node *n, TypeExpr *expected, bool allowpending = false) {
        NodeScope ns(*this, n);
        auto cyclecalls = frames.back().cyclecalls;
        auto v = n->Check(*this, expected);
        // Only a builtin receiver can supply the element type of a pending
        // array. A read of it in a receiver's arguments is still a read.
        if (!allowpending) RequireComplete(v.type, n->line);
        if (v.type == fntype && !Is<Ident>(n) && !Is<FunVal>(n))
            Error(n, "a function value must be a function name or block literal (§7.6); "
                     "evaluate runtime expressions separately");
        NoteTemp(n, v, cyclecalls);
        if (linearused || (v.type && v.type->lq)) NoteLinearFresh(n, v);
        RecordVal(n, v);
        // A value of a type naming nothing is a consequence of the error
        // reported where the name is written, and says nothing more.
        if (!ast.unknowntypes.empty() && v.type && MentionsUnknown(v.type)) throw Abandoned {};
        return v;
    }

    // Whether t is, or is built on, a struct standing for a type name that
    // names nothing (SStruct::unknown).
    bool MentionsUnknown(const TypeExpr *t) {
        auto any = [&](const vector<TypeExpr *> &ts) {
            for (auto a : ts) if (a && MentionsUnknown(a)) return true;
            return false;
        };
        switch (t->kind) {
            case TY_STRUCT: return t->struc->st->unknown || any(t->struc->args);
            case TY_ENUM: return any(t->enu->args);
            case TY_ARRAY: return MentionsUnknown(t->arr->sub);
            case TY_SLICE: return MentionsUnknown(t->sub);
            case TY_REF: return MentionsUnknown(t->ref->sub);
            case TY_VARIANT: return MentionsUnknown(t->var->adt);
            case TY_FN: return any(t->fn->args) || any(t->fn->rets);
            default: return false;
        }
    }

    // Whether a name t lacks is a consequence of an error reported before:
    // its declaration lost members to a parse error (SStruct::broken,
    // SEnum::broken), or it stands for a name that names nothing.
    static bool LacksByError(const TypeExpr *t) {
        switch (t->kind) {
            case TY_STRUCT: return t->struc->st->broken;
            case TY_ENUM: return t->enu->en->broken;
            case TY_VARIANT: return t->var->adt->kind == TY_ENUM && t->var->adt->enu->en->broken;
            default: return false;
        }
    }

    Val DecayRef(const Val &v);
    // The type DecayRef gives v.
    TypeExpr *DecayedType(const Val &v) {
        return IsPlainRef(v.type) ? LoadType(v.type->ref->sub) : v.type;
    }
    bool KeepsRef(const Val &v, TypeExpr *dt);
    Node *AutoRef(Node *n, Val &v, bool writes = true);
    void SlotRoots(Val &v);
    void NoteWritableRef(VarDef *d, Node *at);
    VarDef *RelyOnNonneg(const Val &v, Node *at);
    void RelyOnConstant(ConstUse &use, VarDef *d);
    void RelyOnNamed(const Val &v, Node *at);
    bool TypeFixesExtent(VarDef *d, bool cap);
    void RelyOnExtent(ConstUse &use, VarDef *d, bool cap);
    void CheckVarExtent(VarDef *d, Node *at);
    TypeExpr *StorageType(const Val &v);
    bool BindsRef(const Val &v, TypeExpr *dt);
    bool IsNonFixedLValue(const Val &v);
    bool IsNonFixedRef(const Val &v);
    bool Referenceable(Node *n, const Val &v);
    bool FieldsInFrame(Dot *d);
    [[noreturn]] void NoResizableRef(Node *at);
    bool UserRefOf(Node *n);
    bool IsOwnLocal(Node *n);
    bool ImplicitCopy(const Val &v, Node *n, TypeExpr *dt);
    [[noreturn]] void ImplicitCopyError(Node *n);
    void RequireCopyable(const Val &v, Node *n, TypeExpr *dt) {
        if (ClassOf(dt) == SC_ROOT && (v.lvalue || IsPlainRef(v.type)))
            Error(n, "root owners cannot be copied; bind a reference instead");
        if (ImplicitCopy(v, n, dt)) ImplicitCopyError(n);
    }
    void CheckBranchCopy(const Val &v, Node *n, TypeExpr *dt, Val &out);
    void RefCopyWarning(Node *n);
    // The redundant `&x` branches an argument's copy noted (Val::refcopies),
    // where its parameter takes the copy rather than binding them.
    void RefCopyWarnings(const Val &v) {
        for (auto n : v.refcopies) RefCopyWarning(n);
    }
    // The value path of a call's argument checked before its parameter's
    // type is known: the argument, then each branch a control construct on
    // it checks next. A reference parameter binds such a construct's
    // branches by reference, so the copy CheckBranchCopy would report, and
    // the redundant `&` of a branch the copy loads, are left to the
    // argument's check against its parameter.
    Node *argpath = nullptr;
    struct PathScope {
        TypeCheck &tc;
        Node *saved;
        PathScope(TypeCheck &t, Node *n) : tc(t), saved(t.argpath) { tc.argpath = n; }
        ~PathScope() { tc.argpath = saved; }
    };
    // The value path of a control construct whose branches no destination
    // type adapts, checked a first time to learn whether they join as a
    // slice (CheckJoin): the construct, then each branch it checks next, a
    // construct there included, whose value the first one settles. The copy
    // CheckBranchCopy would report waits for that as well.
    Node *joinpath = nullptr;
    struct JoinPathScope {
        TypeCheck &tc;
        Node *saved;
        JoinPathScope(TypeCheck &t, Node *n) : tc(t), saved(t.joinpath) { tc.joinpath = n; }
        ~JoinPathScope() { tc.joinpath = saved; }
    };
    // Whether a construct with destination type `dest` makes its value a
    // copy of the branch taken (CheckBranchCopy): where it has none.
    static bool CopiesBranch(TypeExpr *dest) { return !dest || dest->kind == TY_VOID; }
    // Where the check of each control construct among a call's arguments
    // began, by its position: such an argument may be checked once more
    // ahead of phase 2 (BindBranchByRef).
    using ArgMarks = vector<pair<size_t, FlowMark>>;
    static const FlowMark *MarkOf(const ArgMarks &marks, size_t i) {
        for (auto &m : marks) if (m.first == i) return &m.second;
        return nullptr;
    }
    void BindBranchesByRef(vector<Node *> &argnodes, vector<Val> &argvals,
                           const vector<TypeExpr *> &paramtypes, SFunction *sf,
                           const ArgMarks &premarks, int skip = -1,
                           size_t end = SIZE_MAX);
    void BindBranchByRef(Node *&n, Val &v, TypeExpr *pt, TypeExpr *declared,
                         const FlowMark *pre);
    Val CheckInferredResult(Node *&n, FnSpec *tspec);
    // A parameter that takes the value -- a slice, or a fixed-class value
    // that a non-fixed one constructs by copy (an array of another kind
    // into a static-capacity limited array, §4.2) -- takes the argument
    // itself: the reference the argument loop made of a non-fixed lvalue
    // (§4.1) is undone, so the adaptation is the plain one.
    void UnrefForValueParam(Node *&a, TypeExpr *pt) {
        if (pt->kind != TY_SLICE && (pt->kind == TY_REF || ClassOf(pt) != SC_FIXED)) return;
        if (auto u = Is<Unary>(a); u && u->synth) a = u->child;
    }
    Val CheckValue(Node *&n, TypeExpr *expected, bool callsite = false, bool branchcopy = false,
                   bool inferred = false);

    // RefArg binds an argument by reference before the callee is known; at a
    // `const` parameter nothing writes through that reference.
    Val CheckArg(Node *&n, TypeExpr *expected) {
        SlotScope ss(*this, false);
        if (auto u = Is<Unary>(n); u && u->synth && expected->kind == TY_REF && expected->cq)
            u->writes = false;
        return CheckValue(n, expected, true);
    }

    Val CheckValueAt(Node *&n, TypeExpr *expected, Dest d, bool callsite = false);
    Val Operand(Node *n, bool optindex = false);

    string fitfail;  // A specific reason from the last failing FitsAt, if any.

    void MustFit(Val &v, Node *n, TypeExpr *dt);
    void CheckArrayCount(Node *n, TypeExpr *t, int64_t count) {
        if (count > MAX_VALUE_SIZE)
            Error(n, cat("array length ", count, " exceeds the 2^48 element limit (§10.4)"));
        if (!t || t->kind != TY_ARRAY) return;
        auto a = t->arr;
        auto ls = a->akind == A_VAR ? (a->lenstorage < 0 ? IS_U32 : (IntStorage)a->lenstorage)
                  : a->akind == A_LIMITED && !a->sizeexpr ? IS_U32 : IS_U64;
        if (ls != IS_VARINT && IntBits(ls) < 64 &&
            (uint64_t)count >= (1ull << IntBits(ls)))
            Error(n, cat("array length ", count, " exceeds storage range of ", TypeStr(t)));
    }
    bool FitsAt(Val &v, TypeExpr *dt);
    bool FitsPlain(Val &v, TypeExpr *dt);
    static string ConstStr(const Val &v);
    Val CheckCond(Node *&n);
    void CheckRequirement(const Requirement *req, Node *cond, const FnSpec *promiser = nullptr);
    bool TestOptIndex(Node *&n, const Val &v);
    string OptIndexWhy(Node *at, TypeExpr *t);
    [[noreturn]] void OptIndexError(Node *at, TypeExpr *t) { Error(at, OptIndexWhy(at, t)); }
    TypeExpr *UnifyBranch(TypeExpr *a, TypeExpr *b, Node *at, bool wantvalue);
    Val VoidVal();
    // The branch-merging checkers below give a construct that diverges on
    // every path the null "bottom" type, which unifies with any sibling
    // branch. That meaning ends at the construct's node: to everything that
    // consumes an expression's value it is a value-less expression, like a
    // call to abort, and reads as void.
    Val VoidIfBottom(Val v) {
        if (!v.type) v.type = v.nominal ? v.nominal : ast.voidtype;
        return v;
    }
    // A branch's value where the branch does not fall through.
    static void Bottom(Val &v) {
        if (v.type && v.type->kind != TY_VOID) v.nominal = v.type;
        v.type = nullptr;
    }
    Val CheckRefOf(Unary *x);
    void FoldInt(TType op, Val &l, Val &r, Val &out, Node *at);
    TypeExpr *UnifyNumeric(Node *at, TType op, Val &lv, Val &rv, TypeExpr *lt, TypeExpr *rt,
                           bool cmp = false);
    bool unifytrial = false;   // UnifyNumeric gives no type rather than an error (NumericBinary).
    void RetypeOperand(Node *&n, Val &v, TypeExpr *ct);
    void RetypeOperands(Node *&left, Node *&right, Val &lv, Val &rv, TypeExpr *ct);
    void RetypeVal(Val &v, TypeExpr *ct);
    Val CheckRefIdentity(Binary *b);
    Val CheckLogical(Binary *b);
    Val CheckBinaryResult(Binary *b, Val &lv, Val &rv, const FlowMark *entry);
    Val NumericBinary(Binary *b, Val lv, Val rv, TypeExpr *&ct, bool trial);
    void DecidedComparison(Binary *b, const Val &lv, const Val &rv, TypeExpr *lt, TypeExpr *rt);
    Val NumericUnary(Unary *u, const Val &v, bool trial);
    // A float whose type comes from float literals alone (§6.3): a constant,
    // a literal parameter (§7.7), or a Val::litfloat.
    static bool LitFloat(const Val &v) {
        return v.type && v.type->kind == TY_FLT && (v.ck == CK_FLT || v.unsized || v.litfloat);
    }
    // The integer constants a value may be, lo to hi: a constant's value, or
    // a construct's constants (Val::litint). A u64 constant above i64.max is
    // left to the rules for constants alone.
    static bool IntConsts(const Val &v, int64_t &lo, int64_t &hi) {
        if (v.ck == CK_INT && !v.uns) { lo = hi = v.ival; return true; }
        if (v.litint) { lo = v.litlo; hi = v.lithi; return true; }
        return false;
    }
    static bool ConstsFit(const Val &v, IntStorage s) {
        int64_t lo, hi;
        return IntConsts(v, lo, hi) && FitsIntStorage(lo, false, s) && FitsIntStorage(hi, false, s);
    }
    // The constants a value is computed from, lo to hi: IntConsts', or a
    // Val::flexint's.
    static bool FlexConsts(const Val &v, int64_t &lo, int64_t &hi) {
        if (v.flexint) { lo = v.litlo; hi = v.lithi; return true; }
        return IntConsts(v, lo, hi);
    }
    static bool FlexFits(const Val &v, IntStorage s) {
        return FitsIntStorage(v.litlo, false, s) && FitsIntStorage(v.lithi, false, s);
    }
    string ConstsNoFit(const Val &v, TypeExpr *t) {
        if (v.notconst)
            return cat("~", v.litlo, " does not fit ", TypeStr(t), ": ", v.litlo, " does not");
        if (v.flexint && v.litlo == v.lithi)
            return cat("constant ", v.litlo, " does not fit ", TypeStr(t));
        if (v.flexint)
            return cat("the constants ", v.litlo, " to ", v.lithi, " it is computed from do not "
                       "all fit ", TypeStr(t));
        if (!v.litint) return cat("constant ", ConstStr(v), " does not fit ", TypeStr(t));
        return cat("the branches' constants ", v.litlo, " to ", v.lithi, " do not all fit ",
                   TypeStr(t));
    }
    static void IntToFloat(Val &v, TypeExpr *ft);
    void ToFloat(Node *&n, TypeExpr *from, TypeExpr *ft);
    void RetypeFlex(Node *&n, TypeExpr *t);
    void RetypeFlexInt(Node *n, TypeExpr *t);
    void RetypeBranch(Node *&n, TypeExpr *t);
    void RetypeBranches(Node *x, TypeExpr *t);

    // Redundant casts (§6.3): an explicit `as` whose deletion would leave
    // the program meaning the same is a warning. The checker follows each
    // cast up the expression while the value without it (CastAlt::alt) could
    // still come to the same, and each check of the cast gives a verdict
    // where its consumer tells (CastVerdict).
    struct CastAlt {
        AsCast *cast = nullptr;
        Val operand;          // The cast's operand, a value (DecayRef).
        Val raw;              // The operand as checked, which an argument passes.
        Val alt;              // The value of the node followed, without the cast.
        // Followed past the cast's consumer (FollowCast): the node is one
        // that consumed the operand's value, directly or not.
        bool pending = false;
        // A float of literals and integers the deletion leaves (litfloat)
        // where the node's value is a plain float computes at whatever type
        // it settles at: the type that has to be, the one the cast gave.
        TypeExpr *settle = nullptr;
        TypeExpr *reach = nullptr;   // The type the operand reaches, for the warning.
    };
    unordered_map<Node *, CastAlt> castalts;
    // Nodes whose value a cast the checker follows would change: the cast
    // itself, unless its operand's value is the same, and every node a
    // deletion's difference was followed through. A cast's verdict never
    // rests on another such value beside it, which that one's deletion
    // could change as well.
    unordered_set<Node *> casttyped;
    // The direct arguments of a builtin call no function of its name
    // matched: without a cast, one might (CheckNamedCall).
    unordered_set<Node *> builtinfallback;
    vector<Warning> castverdicts;   // The verdicts of checks that stand.
    void ForgetCastAlt(Node *n) {
        castalts.erase(n);
        casttyped.erase(n);
    }
    bool InGenericCode();
    bool Converts(const Val &v, TypeExpr *t);
    // Whether two integer types are alike in being an index or bound type:
    // both plain, or both of one array and kind (§3.11).
    static bool SameIndex(const TypeExpr *a, const TypeExpr *b) { return SameIndexT(a->ix, b->ix); }
    // Whether a value of type `from` is implicitly one of index, bound or
    // optional index type `to` (§3.11): of the same array, no wider, with
    // nothing `to` cannot hold. Two widths of an optional index have
    // different nulls, so one is not the other.
    static bool IndexFits(const TypeExpr *from, const TypeExpr *to) {
        if (!IsIndexT(from) || !IsIndexT(to) || from->ix->arr != to->ix->arr) return false;
        if (from->ix->opt) return to->ix->opt && from->intstorage == to->intstorage;
        return (to->ix->upto || !from->ix->upto) && ImplicitInt(from->intstorage, to->intstorage);
    }
    static bool SameNum(TypeExpr *a, TypeExpr *b) {
        if (!a || !b || a->kind != b->kind) return false;
        if (a->kind == TY_INT) return a->intstorage == b->intstorage && SameIndex(a, b);
        return a->kind == TY_FLT && a->fltstorage == b->fltstorage;
    }
    bool SameNumVal(const Val &a, const Val &b);
    bool SameReach(const CastAlt &a, TypeExpr *at, bool typed);
    bool Reaches(const CastAlt &a, TypeExpr *at, bool typed);
    void NoteCast(AsCast *x, const Val &raw, const Val &cv, const Val &v);
    void FollowCast(Node *n, const CastAlt &a, const Val &tv, const Val &v, TypeExpr *at);
    void JudgeBinaryCasts(Binary *b, Node *l, Node *r, const Val &lv, const Val &rv, const Val &v,
                          TypeExpr *ct);
    void JudgeUnaryCast(Unary *u, Node *c, const Val &r);
    void JudgeCastAt(Node *n, TypeExpr *dt, const Val &v);
    string CastReason(const CastAlt &a, TypeExpr *reach, bool bycast = false);
    void CastVerdict(const CastAlt &a, const string &reason, const AsCast *dependson = nullptr);
    void ReportRedundantCasts();
    // The element types the program's qput calls send, and the qget and qpoll
    // calls with the types they receive (§11.2), for ReportUnsentQueues.
    vector<TypeExpr *> queuesends;
    vector<pair<TypeExpr *, Call *>> queuereceives;
    bool SameQueue(TypeExpr *a, TypeExpr *b);
    void NoteQueue(bool send, TypeExpr *t, Call *c);
    void ReportUnsentQueues();
    bool ElementwiseOK(TypeExpr *t);
    TypeExpr *ElementwiseScalarType(TypeExpr *t);
    TypeExpr *UnsignedLeaf(TypeExpr *t);
    // `written`: the enum type of `Name<T>.Variant`, type arguments and all.
    Val CheckVariantConst(Dot *d, SEnum *en, TypeExpr *written = nullptr);
    Val MergeVals(const Val &a, bool areach, const Val &b, bool breach, Node *at, bool wantvalue);
    Val JoinBranches(const Val &a, bool areach, const Val &b, bool breach, Node *at,
                     bool wantvalue, bool onjoin);
    template<typename F> Val CheckJoin(Node *x, TypeExpr *expected, F check);
    // A join of arrays of different types with no slice among them
    // (JoinBranches), which stands only where a parameter declared a slice
    // takes it.
    void NoArrayJoin(const Val &v) {
        if (v.joinslice && !v.joinhasslice)
            Error(v.joinat, cat("branches have mismatched types: ", TypeStr(v.joina), " vs ",
                                TypeStr(v.joinb)));
    }
    // An argument a slice parameter views whole rather than taking as its
    // first check left it: a control construct's array value, a copy of its
    // branch, or its branches' arrays of different types (§6.4), and a []
    // nothing typed, which the parameter makes a temporary array (§4.2).
    static bool ViewedWhole(Node *arg, const Val &v, TypeExpr *pt) {
        return pt->kind == TY_SLICE &&
               (v.emptyarr ||
                ((v.type->kind == TY_ARRAY || v.joinslice) && IsBranchConstruct(arg)));
    }
    void CheckBranchRoot(const Val &v, int depth, Node *at, const char *construct);
    Val TempCopy(Val v);
    Node *WholeSlice(Node *n);
    Val CheckIf(IfExpr *x, TypeExpr *expected, bool wantvalue);
    Val CheckBranchBody(Node *&body, TypeExpr *expected, bool wantvalue, bool onpath, bool onjoin);
    Val CheckBlockBody(Block *b, TypeExpr *expected, bool wantvalue, bool onpath, bool onjoin);
    Val CheckBlockVal(Block *b, TypeExpr *expected, bool wantvalue);
    Val CheckMatch(MatchExpr *m, TypeExpr *expected, bool wantvalue);
    Val CheckEarlyBlock(EarlyBlock *x, TypeExpr *expected, bool wantvalue);
    void CheckLoopBody(Block *body);
    Scope CheckLoopPasses(Node *x, FlowState &head, const function<void()> &pass);
    Val CheckLoop(LoopExpr *x, TypeExpr *expected, bool wantvalue);
    void CheckWhile(While *x);
    void CheckFor(ForLoop *x);
    int RealFrameIndex();
    Frame &CurRealFrame() { return frames[RealFrameIndex()]; }
    int FindBreakScope(bool forcontinue);
    void CheckBreak(Break *b);
    [[noreturn]] void JumpLeavesDefer(Node *at, const char *what);
    // A loop or block exits in the join of the states at its breaks
    // (NoteBreak) and at its own exit, where it has one (JoinBreakFlow).
    void NoteBreak(int si);
    void JoinBreakFlow(const Scope &sc, bool ownexit);
    void CheckContinue(Node *n);

    // ------------------------------------------------------------------
    // Calls: builtin members, builtins, UFCS, overload resolution with
    // generic inference (§7.1, §7.7), and case-function tag dispatch (§8.2).

    // Return values of the most recent call, for `let a, b = f();`.
    vector<Val> lastcallrets;

    struct MatchInfo {
        // 0 = exact, 1 = generic binding, 2 = coercions, INTTOFLOAT = an
        // integer converted to a float (§6.3), the last resort (ResolveCall).
        static constexpr int INTTOFLOAT = 3;
        SFunction *sf = nullptr;
        int tier = 0;
        vector<pair<string_view, TypeExpr *>> bindings;
        vector<pair<string_view, FnValBind>> fnvals;
        vector<TypeExpr *> paramtypes;  // Concrete, one per declared parameter.
        vector<int> litparams;          // Literal arguments to type variables (§7.7).
        FnSpec *env = nullptr;          // Lexical parent for nested functions.
        // The parameters the call's arguments bind, in order; the rest take
        // their defaults (§7.1).
        size_t nwritten = 0;
    };

    // Literal parameters (§7.7). A literal at a call site is checked against
    // every type the parameter adapted to, in the callee and in anything it
    // passed the literal on to, once the whole program is checked and those
    // records are complete.
    struct LitCheck {
        FnSpec *spec = nullptr;
        int param = 0;
        Val lit;
        Node *at = nullptr;
    };
    vector<LitCheck> litchecks;
    bool litrecord = true;   // Off while overloads are tried: only the chosen one records.
    void RecordLitAdapt(const Val &v, TypeExpr *t, Line at);
    void NoteLitArgs(FnSpec *spec, vector<Val> &argvals, Node *at);
    void VerifyLiterals();

    // Calls whose inferred floating return parameter can still take f32
    // context from a containing call. This is syntax-local: storing the
    // result, casting it, or passing it through an overload commits it.
    unordered_set<Node *> contextualfloats;
    void ContextualFloatCall(Call *c, vector<SFunction *> &cands, FnSpec *env,
                             vector<Node *> &argnodes, vector<Val> &argvals,
                             MatchInfo &best, TypeExpr *expected, string_view name);
    Val CheckCall(Call *c, TypeExpr *expected);
    Val CheckNamedCall(Call *c, Ident *id, TypeExpr *expected);
    vector<SFunction *> LookupLocalFns(string_view name, FnSpec *&env);
    FnValBind LocalFnValue(const vector<SFunction *> &fns, FnSpec *env);
    Val CheckUfcsCall(Call *c, Dot *d, TypeExpr *expected);
    Val ResolveCall(Call *c, vector<SFunction *> &cands, FnSpec *env, string_view name, Val *preval,
                    Node *&prenode, const FlowMark &entry, bool *nomatch = nullptr,
                    TypeExpr *expected = nullptr);
    void MatchCandidates(Call *c, vector<SFunction *> &cands, FnSpec *env, vector<Val> &argvals,
                         vector<MatchInfo> &tied, vector<MatchInfo> &converting, string *failures,
                         string_view name);
    bool SameMatch(MatchInfo &a, MatchInfo &b);
    void JudgeCallCasts(vector<SFunction *> &cands, MatchInfo &best, vector<Node *> &argnodes,
                        vector<Val> &argvals, const function<bool(vector<Val> &)> &resolves);
    void RecheckArgs(Call *c, vector<SFunction *> &cands, MatchInfo &mi, FnSpec *denv,
                     vector<Node *> &argnodes, int skip, const function<void()> &atskip,
                     const FlowMark &entry);
    // A call checked as an operand of a call that is `discovering` is checked
    // again, in full, in that call's phase 2, so its own phase 2 waits for
    // that check: run at every level of a nesting, it would double the
    // checks per level. `phase2waits` holds the calls whose last check
    // waited, `nowait` the one CheckWaitingArg checks again in full.
    unordered_set<Node *> phase2waits;
    Node *nowait = nullptr;
    bool Phase2Waits(Call *c) {
        auto &p = cur.nodepath;
        return c != nowait && p.size() > 1 && p.back().node == c && p[p.size() - 2].discovering;
    }
    void CheckWaitingArg(Call *c, Node *a, const FlowMark *pre, bool rewound = false);
    void TakeArgsAsChecked(Call *c, vector<Node *> &argnodes, const FlowMark &entry);
    void CalleesReturn(const vector<FnSpec *> &specs, bool argsreach);
    // `defaults`: the call may leave out parameters that have a default
    // (§7.1), which ResolveCall then passes. Tag dispatch and rendering
    // hooks give every argument.
    bool TryMatch(SFunction *sf, Call *c, vector<Val> &argvals, MatchInfo &mi, string &why,
                  bool defaults = false);
    FnSpec *ParamDefaultEnv(const MatchInfo &mi);
    void AddParamDefaults(Call *c, MatchInfo &best, vector<Node *> &argnodes,
                          vector<Val> &argvals, bool receiver, FnSpec *env);
    template<typename F> void InParamDefault(Call *c, const MatchInfo &mi, FnSpec *env,
                                             size_t param, F f);
    void DefaultScopeName(string_view name, Node *at, bool fnonly);
    void RefArg(Node *&a, Val &v);
    TypeExpr *NaturalType(const Val &av);
    TypeExpr *UnifyArg(TypeExpr *pt, Val &av, vector<pair<string_view, TypeExpr *>> &b, int &tier);
    TypeExpr *UnifyArgRaw(TypeExpr *pt, Val &av, vector<pair<string_view, TypeExpr *>> &b,
                          int &tier);
    static TypeExpr *ArrayLeaf(TypeExpr *t) {
        while (t->kind == TY_ARRAY) t = t->arr->sub;
        return t;
    }
    TypeExpr *LitElemsAt(const Val &av, TypeExpr *dt, bool &tofloat, string *why = nullptr);
    bool HasGenerics(TypeExpr *t);
    bool HasOpaque(TypeExpr *t);
    bool BindTypes(TypeExpr *pt, TypeExpr *at, vector<pair<string_view, TypeExpr *>> &b,
                   bool *extent_mismatch = nullptr);
    TypeExpr *SubstOwn(TypeExpr *pt, vector<pair<string_view, TypeExpr *>> &b);
    Val TryDispatch(Call *c, vector<SFunction *> &cands, FnSpec *env, vector<Node *> &argnodes,
                    vector<Val> &argvals, string_view name, const FlowMark &entry,
                    const ArgMarks &premarks);

    // ------------------------------------------------------------------
    // Specialization: find or create the FnSpec for a resolved call and
    // check its body (once) in call-graph order.

    // How many specializations of one function may be in progress on one
    // compile-time call path (§7.8), and instantiations of one type on one
    // chain of instantiations (§3.2), the way C++ bounds template
    // instantiation depth: a recursion whose types never repeat would
    // otherwise instantiate without end.
    static constexpr int MAXNESTEDSPECS = 16;
    FnSpec *GetOrCreateSpec(MatchInfo &mi, vector<Val> &argvals, Node *callnode);
    void CheckDistinctParam(const SFunction *sf, size_t i, TypeExpr *pt);
    void CheckDistinctArgs(SFunction *sf, const vector<TypeExpr *> &types, const vector<Val> &argvals,
                           const vector<RootArg> &roots, Node *callnode, bool after);
    void LoadSliceArgs(vector<Val> &argvals, const vector<TypeExpr *> &ptypes);
    void RefSliceArgs(vector<Val> &argvals, const vector<TypeExpr *> &ptypes, Line at);
    void NoteHeld(Val &av, TypeExpr *slice);
    bool KeepsClasses(FnSpec *spec, vector<RootArg> &args, const vector<Val> &argvals);
    bool HasView(Val &av, TypeExpr *pt, int reach, SFunction *sf);
    // The class root of parameter p's view in spec's body (FnSpec::views),
    // or null where it has none or the slot holds static data.
    static VarDef *ViewClassOf(const FnSpec *spec, size_t p) {
        if (p >= spec->views.size() || spec->views[p].cls <= 0 ||
            spec->views[p].cls >= (int)spec->classroots.size())
            return nullptr;
        return spec->classroots[spec->views[p].cls];
    }
    void ValidateCycle(FnSpec *spec, Node *callnode);
    static FnSpec *CycleHead(FnSpec *s);
    void JoinCycle(FnSpec *spec, Node *callnode);
    void NoInferredRefResult(FnSpec *spec, Line at);
    // A store the cycle store rule refuses (§7.8), or admits only while the
    // threaded classes it relies on stay threaded, made by a function that is
    // neither recursive nor yet known to be in a cycle. A function calling
    // back into one is in it from its first statement, but becomes known to
    // be only at that call (JoinCycle), where its first such store the rule
    // refuses is an error, and the others rely on their classes from then
    // on. One whose check ends outside any cycle drops its own.
    string_view FrameFnName(int fi);
    static VarDef *UltimateRoot(VarDef *v);
    bool SameStorage(VarDef *a, VarDef *b);
    void ValidatePoolArgs(FnSpec *spec, vector<Val> &argvals, Node *callnode);
    // A reference or slice parameter class its creating call rooted exactly,
    // which every call back into the recursive cycle passes on as that call
    // did: in every activation it points where that argument did, so where
    // that is outside the cycle, a reference rooted at it may be stored
    // inside the cycle as one rooted at a pool may (§7.8). Or, bounded, one
    // that points outside the cycle in every activation, though not at the
    // same storage. Nothing makes a back edge pass it on, so it is
    // restricted only once a store relies on it: a call back into the cycle
    // passing something else is then an error at that store; one checked
    // before any store leaves it pass-down-only.
    struct ThreadedClass {
        bool broken = false;
        string why;                  // What broke or bounded it, as the diagnostics say.
        // The classes created from its parameters' values, or given them at a
        // back edge: each points where it does only while it stays threaded.
        vector<VarDef *> heirs;
        // Its arguments are read through a threaded class or out of a
        // variable rather than rooted at one exactly, or a call back into the
        // cycle passes it other storage outside the cycle (PointsOutside): in
        // every activation it points outside the cycle, though not at the
        // same storage.
        bool bounded = false;
        // A call back into the cycle passes it storage reached through
        // another threaded class: storage that only that class's mapping
        // names, which the entry call's arguments for this one do not.
        bool elsewhere = false;
    };
    unordered_map<VarDef *, ThreadedClass> threadedclasses;
    size_t threadbounds = 0;   // Classes BoundThread bounded or ThreadElsewhere marked, for
                               // a cycle's rounds to settle.
    void ValidateThreadArgs(FnSpec *spec, vector<Val> &argvals, Node *callnode);
    bool PointsOutside(VarDef *pr, const Roots &v, vector<VarDef *> &through);
    void BoundThread(VarDef *cls, const string &why);
    void ThreadElsewhere(VarDef *cls, const string &why);
    bool ThreadedElsewhere(VarDef *r);
    void NoteThreadedClass(VarDef *cls);
    bool ThreadedChain(VarDef *r);
    bool ThreadStorable(VarDef *r);
    void Unthread(VarDef *cls, const string &why);
    string CycleStoreError(VarDef *root, const string &more = {});
    template<typename F>
    void NeedOnPath(FnSpec *spec, FnSpec::Need need, Node *at, int n, F step);
    void ValidateNeeds(FnSpec *spec, Node *callnode);
    void AddNeed(FnSpec *s, FnSpec::Need need);
    // The root being checked is a function nothing calls (CheckStandalone).
    bool uncalled = false;
    // The record of a callee a call reads: the callee's own once it is
    // checked, the round before's while it is in progress (a back edge), and
    // none in a cycle's first round.
    static const FnRecord *RecordOf(const FnSpec *spec) {
        return spec->inprogress ? spec->prev.get() : &spec->record;
    }
    void CheckSpecBodyOnce(FnSpec *spec, vector<Val> *argvals, Line callline,
                           Call *call = nullptr);
    bool SameRecord(const FnRecord &a, const FnRecord &b, const FnSpec *spec);
    bool ExternValueOk(TypeExpr *t, string &why);
    bool ExternParamOk(TypeExpr *t, string &why);
    bool DylibValueOk(SFunction *sf, TypeExpr *t, string &why);
    void CheckExternSpec(FnSpec *spec);
    void CheckExport(SFunction *sf);
    int ClassDepth(VarDef *r);
    vector<VarDef *> NarrowedOptionals(const MatchInfo &mi);
    int EnvReach(const MatchInfo &mi);
    void CheckSpecBody(FnSpec *spec, vector<Val> *argvals, Line callline, Call *call = nullptr);
    void RecordReturn(FnSpec *tspec, vector<Val> &vals, Node *at);
    void CheckPromise(FnSpec *spec);
    void NamedResultCopyWarning(FnSpec *spec);
    Val RetAltVal(FnSpec *spec, const RootAlt &alt, vector<Val> &argvals, TypeExpr *t, Node *at,
                  bool stored = false);
    int HeldParam(FnSpec *spec, const Val &v);
    Val CallResult(Call *c, FnSpec *spec, vector<Val> &argvals);
    void ReturnThroughCalls(Val &v, int tf, Return *r);
    void CheckReturn(Return *r);
    FnSpec *EnsureThreadSpec(SFunction *sf, Line l);
    // The thread entry points whose bodies are still to be checked, each with
    // the line of the spawn that made it (EnsureThreadSpec, CheckSpawned).
    vector<pair<FnSpec *, Line>> spawned;

    // ------------------------------------------------------------------
    // Struct and variant literals (§4.2). The per-node entry is
    // StructLit::Check in typecheck_nodes.h.

    // Where one literal's initialized fields and elements point.
    struct LitDeep {
        Roots roots;
        bool byteview = false;
    };
    bool InitOrderStoreSafe(Node *n, TypeExpr *dest);
    bool InitOrderSafe(Node *n, set<FnSpec *> &visiting, FnSpec *callee = nullptr);
    LitDeep CheckInits(StructLit *sl, vector<Field> &fields, vector<TypeExpr *> &ftypes,
                       string_view what, TypeExpr *selft);
    void CheckSelfInit(Node *n, TypeExpr *ft, TypeExpr *selft);

    // ------------------------------------------------------------------
    // Statements.

    void CheckStmt(Node *n);
    void CheckStmtExpr(Node *n);

    // `defer` (§6.6). The bodies being checked, as the count of SK_DEFER
    // scopes open in any frame, so that a program without one pays a test
    // per identifier; what each body names of the variables declared
    // outside it (NoteDeferMention), for CheckDefers.
    int deferbodies = 0;
    unordered_map<Defer *, vector<VarDef *>> defermentions;
    // The arrays each body shrinks (NoteDeferShrink), for the exits that run
    // it after their value is complete (DeferShrinksAtExit), and, for a
    // grow-only array in scope at the defer, for each exit that runs the body
    // (DeferShrinksLeaving), with the GrowOnlyShrinkAt arguments that judge it.
    struct DeferShrink {
        VarDef *root;
        TypeExpr *bound;
        bool growonly;
        bool atexits = false;
        string op, what;
        TypeExpr *arr = nullptr;
        bool viaclass = false;
        bool operator==(const DeferShrink &o) const {
            return root == o.root && bound == o.bound && growonly == o.growonly;
        }
    };
    // Each body's, with the variables in scope at the defer and the store
    // events the body made.
    struct DeferShrinks {
        vector<DeferShrink> list;
        int vars = 0;
        pair<size_t, size_t> events { 0, 0 };
    };
    unordered_map<Defer *, DeferShrinks> defershrinks;
    // While DeferShrinksLeaving judges a body's shrink: the end of the
    // variables ShrinkScanVars walks, and the body's store events, which
    // follow the shrink as far as that judgment goes (StoredLater).
    int scanvarsend = INT_MAX;
    pair<size_t, size_t> laterevents { 0, 0 };
    void NoteDeferShrink(VarDef *root, TypeExpr *bound, bool growonly, const string &op = {},
                         const string &what = {}, TypeExpr *arr = nullptr, bool viaclass = false);
    void DeferShrinksAtExit(Node *at, const Val &v, TypeExpr *t, int from, const char *exit);
    void DeferShrinksLeaving(Node *at, int from);
    void CheckDefer(Defer *d);
    bool InDeferBody();

    // ------------------------------------------------------------------
    // Linear values (§5.5; typecheck_linear.h): the obligation
    // a `linear` value carries, as flow state of the variable holding it.

    // Set by the first variable or value that carries one: a program
    // without any pays a test where the rules below would look.
    bool linearused = false;
    // A linear field of a struct type, by value at any depth: its path of
    // field names, each after a '.', and its type. A struct's are numbered
    // in declaration order, which is their bit in LinearFlow::empty.
    struct LinearLeaf {
        string path;
        TypeExpr *type;
    };
    static constexpr size_t MAXLINEARLEAVES = 32;
    void LinearLeaves(TypeExpr *t, const string &prefix, vector<LinearLeaf> &out);
    uint32_t LinearLeafMask(TypeExpr *t);
    uint32_t LitEmptyLeaves(Node *n, TypeExpr *t);
    static bool HoldsNothing(Node *n);
    TypeExpr *LinearPointee(TypeExpr *t);
    bool LinearTracked(TypeExpr *t);
    void TrackLinear(VarDef *vd);
    bool InTrusted();
    string LinearWhere(const Node *at);
    static LinearFlow JoinLinear(const LinearFlow &a, const LinearFlow &b);
    void UseLinear(VarDef *vd, const Node *at);
    void ConsumeVar(VarDef *vd, Node *at);
    void ConsumeLinear(Node *n, bool pointee = false);
    VarDef *LinearVarNamed(Node *n);
    bool LinearPlace(Node *n);
    Val BorrowLinear(Node *n, Val v);
    void NoteLinearFresh(Node *n, const Val &v);
    void NoLinearDropped(size_t base);
    void RequireLinearConsumed(int base, const Node *at, const string &exit, FnSpec *ending);
    void LinearScopeEnd(const Scope &s, int scopeidx);
    void RunLinearClaims(int fromscope);
    void LinearAgree(Node *at, const char *construct);
    void NoteLinearFill(Node *at);
    void ClearLinearEmpties(Node *at);
    bool LinearPath(Node *n, VarDef *&base, uint32_t &bits, bool &whole);
    int DeferDepth();
    void GuardLinearArrays(VarDecl *decl, VarDef *d);
    bool LinearAssign(Node *at, const LVal &lv, TypeExpr *target);
    void CallMayPropagate(Node *at, FnSpec *spec, string_view name);
    Val CheckTake(Call *c, vector<Node *> &args);
    Val CheckReplace(Call *c, vector<Node *> &args);
    // The obligations as they are, to tell what a `defer` body consumed
    // (CheckDefer) and take them back to.
    struct LinearSnapshot {
        vector<pair<VarDef *, LinearFlow>> vars;
        size_t fresh = 0;
    };
    LinearSnapshot SaveLinear();
    void RestoreLinear(const LinearSnapshot &o);
    void NoteDeferMention(VarDef *v);
    void CheckDefers();

    // ------------------------------------------------------------------
    // Coroutines (§7.16; typecheck_coro.h).

    // The frame instances made and not laid out yet (SettlePending), the
    // yields the layout checks have counted, and whether the globals are
    // all initialized, before which a body's check depends on their order.
    vector<CoroInst *> pendingframes;
    set<Yield *> coroyields;
    bool globalsdone = false;
    // A frame's layout check types its coroutine's body where the frame's
    // type is first needed, which is no point of the program's run. It is
    // checked as a root of its own, with no caller's state around it and
    // every global taken as initialized (LayoutRoot), and the
    // specializations its calls make are kept apart from the program's
    // (SpecsOf), so that no call outside a layout check reuses one checked
    // with those assumptions.
    int layoutdepth = 0;
    unordered_map<SFunction *, vector<FnSpec *>> layoutspecs;
    vector<FnSpec *> &SpecsOf(SFunction *sf) { return layoutdepth ? layoutspecs[sf] : sf->specs; }
    struct LayoutRoot;
    void BeginFrameInst(StructInst *inst, Line at,
                        vector<pair<string_view, TypeExpr *>> &bindings);
    int AddStateField(CoroInst *ci, string_view name, TypeExpr *t);
    bool HoldsFrame(TypeExpr *t);
    bool FlatWithFrames(StructInst *si);
    void CoroSignature(CoroInst *ci);
    void SettleFrame(CoroInst *ci, Line at);
    void SettlePending();
    void FinishFrames();
    CoroInst *CurCoro();
    void BeginCoroSpec(FnSpec *spec, Line callline);
    void CoroPrologue(FnSpec *spec);
    Node *StateField(Line line, VarDef *frame, string_view field);
    Node *FrameIdent(Line line, VarDef *frame);
    string_view SlotName(FnSpec *spec, VarDef *v);
    TypeExpr *SlotType(TypeExpr *t);
    int CoroSlot(FnSpec *spec, VarDef *v, Node *at);
    void CheckSuspension(Yield *y);
    void CoroForLoop(ForLoop *fl, Yield *y);
    void CoroForVars(ForLoop *fl, TypeExpr *ctr, TypeExpr *end);
    Val CheckYield(Yield *y);
    void CheckCoroReturn(Return *r, int tf);
    Val CheckResume(Call *c, vector<Node *> &args, Val *precv, TypeExpr *expected);
    Val CheckResult(Call *c, vector<Node *> &args, Val *precv, TypeExpr *expected);
    Val CheckCoroCall(Call *c, SFunction *sf, vector<Node *> args, TypeExpr *expected);
    Val CheckLoweredCall(Call *c, SFunction *sf, TypeExpr *expected);
    void CheckVarDecl(VarDecl *vd, bool global);
    void CheckBindingRoot(VarDef *d, const Val &v, Node *at);
    void CheckCycleInit(TypeExpr *t, const string &var, int fi, int calls,
                        VarDef *local = nullptr);
    void AssignableClassCheck(TypeExpr *t, Node *at);
    void CheckAssign(Assign *a);
    void RecordLocation(Node *lval, const LVal &held, bool throughref, Line at);
    Val CheckAssignedValue(Assign *a, TypeExpr *target, TypeExpr *arr, const Roots &built,
                           Dest dest);
    void CheckRebind(Assign *a, LVal &lv);
    bool InGenericBody();
    bool PointeeWritable(LVal &lv, Node *at);
    void PointeeAssign(Assign *a, LVal &lv, const LVal &at);
    // `via`: how a store through a reference reached slice variable vd
    // (" through a reference"), where it did not assign vd itself.
    bool CheckRefRebindRoot(Node *at, VarDef *vd, const Val &rv, const string &via = {});
    // A slice stored into the slot of type `slice` a reference to a slice
    // names: into storage r owns, or where `bound`, storage r's references
    // lead to.
    bool StoreIntoSlot(Node *at, VarDef *r, bool bound, TypeExpr *slice, const Val &v,
                       const string &via);
    bool RebindSliceVar(Node *at, VarDef *sv, const Val &v, const string &via);
    // The slice variable storage r is, whose own slot a reference to a slice
    // may name; null for any other storage.
    static VarDef *SliceVarOf(VarDef *r) {
        return r && r->type && r->type->kind == TY_SLICE ? r : nullptr;
    }
    void CompoundAssign(Assign *a, TypeExpr *st, bool writable);
    void NoLetAssign(Node *at, const LVal &lv);
    void NoLetReassign(Node *at, const VarDef *vd, const char *verb, const char *done);
    void NoCopyWrite(Node *at, const LVal &lv);
    bool WholeWritable(const LVal &lv);
    void CheckIncDec(IncDec *x);
    [[noreturn]] void NoIndexUpdate(Node *at, const char *op, TypeExpr *st);

    // ------------------------------------------------------------------
    // Builtins (§3.7, §9.3, §11.2) and array members (§3.3, §5.4).

    Val CheckBuiltin(Call *c, const BuiltinDef &d, vector<Node *> &args, Val *precv);
    Val CheckElemSliceArg(Call *c, const char *op, Node *arg, TypeExpr *elem, TypeExpr *what);
    void CheckByteOut(Call *c, Node *out, const string &form);
    void CheckPrintable(Call *c, const char *what, vector<Node *> &args, size_t i,
                        const Val *out = nullptr);
    // The types on the path from an argument to the part being checked
    // (CheckRenderable), and the ones met again on it: types that reach
    // themselves through references.
    struct RenderSeen {
        vector<TypeExpr *> path, recurring;
    };
    TypeExpr *OverloadedPart(Call *c, TypeExpr *t, vector<TypeExpr *> &seen);
    void CheckRenderable(Call *c, const char *what, TypeExpr *t, Node *at, RenderSeen &seen,
                         Val value, const Val &out, bool hasheader);
    FnSpec *UserFormat(Call *c, TypeExpr *t, const Val &value, const Val &out, Node *arg,
                       bool hasheader);
    FnSpec *UserFormatIn(Call *c, TypeExpr *t, string_view ns, const Val &value, const Val &out,
                         Node *arg, bool hasheader);
    StrLit *ConstStrLit(Node *n);
    const string *EmbedShader(Call *c, vector<Node *> &args);
    const string *EmbedFile(Call *c, vector<Node *> &args);
    void CheckGrowShrink(Node *at, const char *op, Node *recv, const Val &rv);
    void GrowOnlyAssignKnown(Assign *a, const Roots &built, bool whole);
    // Whether a shrink whose receiver has these roots knows the arrays it
    // frees: none is static data or a temporary (§5.1).
    static bool ShrinkRootsKnown(const Roots &roots) {
        return !roots.Any([](const RootAlt &a) { return !a.root || IsTemp(a.root); });
    }
    // `what` names the array in the diagnostics; `bound` is its type where vd
    // only bounds it (ShrinkTarget), and `arr` the type of the storage shrunk
    // where known, which a parameter's class vd does not say itself.
    // `viaclass`: judged here, recorded for the callers as a class's bound
    // (ShrinkTarget::viaclass).
    void GrowOnlyShrinkAt(Node *c, const string &op, VarDef *vd, const string &what,
                          TypeExpr *bound = nullptr, TypeExpr *arr = nullptr,
                          bool viaclass = false, UsedAfterCache *liveness = nullptr,
                          bool projected = false);
    // Kills (Kill): the part of a holder a checked location path names, a
    // whole assignment's of a value holding no references, and whether those
    // in force empty every slot of a `t` at `base` in container c that can
    // hold a view into an `arr`'s elements, since which event.
    bool KillPath(Node *n, VarDef *&base, string &path);
    void NoteKill(Node *lval, const Roots &loc, TypeExpr *target, const Val &v, size_t at);
    bool KilledFor(VarDef *c, VarDef *base, TypeExpr *t, TypeExpr *arr, size_t &since);
    TypeExpr *KillPartType(const Kill &k);
    bool CallMayWrite(FnSpec *spec, const vector<Val> &argvals, const Kill &k);
    void NoteShrinkOrder(VarDef *root, TypeExpr *bound);
    // While a callee's shrink is judged at a call: the store events the call
    // replayed from `base` on, each with the index of the callee's class
    // event it came from (-1: none, or no order known), and how many of
    // those preceded the shrink. The rest the callee made after it.
    // So are the class events of the caller's own the call added or met
    // from `classbase` on, each with the earliest such origin, which say
    // where the caller's record puts the shrink in turn (NoteShrinkOrder).
    struct CallOrder {
        size_t base = SIZE_MAX;
        const vector<int> *origins = nullptr;
        size_t before = 0;
        const vector<int> *classorigins = nullptr;
        size_t classbase = 0;
    } callorder;
    // While a call replays its callee's stores (ApplyCalleeStores): the
    // class event being replayed, and the origins of the caller's class
    // events from `classbase` on, which AddStoreEvent keeps.
    struct Replay {
        int origin = -1;
        vector<int> *classorigins = nullptr;
        size_t classbase = 0;
    } replay;
    bool StoredLater(size_t i) {
        if (i >= laterevents.first && i < laterevents.second) return true;
        if (i < callorder.base || !callorder.origins) return false;
        auto k = i - callorder.base;
        if (k >= callorder.origins->size()) return false;
        auto o = (*callorder.origins)[k];
        return o >= 0 && (size_t)o >= callorder.before;
    }
    void DropKills(VarDef *container) {
        erase_if(cur.kills, [&](const Kill &k) { return k.container == container; });
    }

    // Every store of a reference, slice or holder value into a container
    // (ast.h StoreEvent), program-wide: a function value's body stores into
    // its lexical function's containers while being checked in another frame.
    vector<StoreEvent> storeevents;
    flat_map<VarDef *, vector<size_t>> containerstores;
    Node *fitnode = nullptr;         // The node MustFit is fitting, for RecordStore.
    // The deepest root among the references a literal under construction
    // holds: its holder root (§9.2). Each literal owns its accumulator, so
    // checking a nested literal cannot replace its enclosing literal's facts.
    void NoteLitElem(LitDeep &deep, Node *at, const Val &v, TypeExpr *t);
    void HolderFromLit(Val &v, const LitDeep &deep);
    bool SameStore(const StoreEvent &o, const StoreEvent &e);
    void AddStoreEvent(const StoreEvent &e);
    void NoteSlotStore(const StoreEvent &e);
    // How NeverStoredError words a grow-shrink array `gs` a value pointing at
    // `roots` may point into: as the array itself where it is the value's one
    // root, else as one it may point into.
    static bool MayPointWording(const Roots &roots, VarDef *gs) {
        return !(roots.alts.size() == 1 && roots.alts[0].root == gs);
    }
    // A store of what points at `roots` (a reference's, or a holder's
    // contents) into container: one event per root, the container's
    // contents updated (§9.2).
    void RecordStore(VarDef *container, const Roots &roots, bool byteview, TypeExpr *pointee,
                     VarDef *src = nullptr, TypeExpr *reached = nullptr, bool bound = false,
                     bool slot = false, bool sliceref = false);
    // Whether a holder may hold a reference into arr: `hit` takes the index
    // of the event that says so, `via` the type of the slot a reference
    // stored there refers to where it leads into arr only through what that
    // slot holds, and `incoming` the by-value holder parameter whose passed
    // contents, not one array exactly, say so (StoreEvent::incoming).
    bool HolderMayPointInto(VarDef *holder, VarDef *arr, TypeExpr *arrtype, size_t from,
                            Line *where, size_t *hit = nullptr, TypeExpr **via = nullptr,
                            VarDef **incoming = nullptr);
    bool HolderMayPointInto(VarDef *holder, VarDef *arr, TypeExpr *arrtype, size_t from,
                            Line *where, set<VarDef *> &seen, size_t *hit,
                            TypeExpr **via = nullptr, VarDef **incoming = nullptr);
    TypeExpr *StoredSlotMayPointInto(VarDef *holder, TypeExpr *pointee, bool sliceref, VarDef *r,
                                     bool exact, VarDef *arr, TypeExpr *arrtype, Line *where,
                                     set<VarDef *> &seen);
    // `origins`: for each store event the call adds, the index of the class
    // event it replays, -1 for any other (CallOrder).
    void ApplyCalleeStores(FnSpec *spec, vector<Val> &argvals, Node *at,
                           vector<int> *origins = nullptr);
    void NoteHolderBinding(VarDef *d, const Val &v, Node *at);

    // Whether a global may hold a reference into a global array is known
    // only once every function has been checked, since a store into it may
    // come from one checked after the shrink (CheckGlobalShrinks). What that
    // judgement follows: every store as it was made -- `storeevents` has a
    // callee's events mapped in place for its first call -- and every
    // binding of a global reference or slice, and what each parameter's
    // class stood for at every call.
    vector<StoreEvent> madestores;
    struct ClassUse {
        Roots roots;               // Where the argument may point (ClassArgRoots).
        VarDef *src = nullptr;     // The container a holder argument is a copy of.
        bool byteview = false;
    };
    map<VarDef *, vector<ClassUse>> classuses;
    void NoteClassUses(FnSpec *spec, const vector<Val> &argvals);
    void NoteClassUse(VarDef *cr, const ClassUse &u);
    void NoteGlobalBinding(VarDef *gd, const Roots &roots, bool byteview, TypeExpr *pointee,
                           Line at);
    // A shrink of a global array, judged against every other global once
    // checking is over (CheckGlobalShrinks), with the instantiation chain
    // its error reports.
    struct GlobalShrink {
        VarDef *arr = nullptr;
        TypeExpr *bound = nullptr;
        Line at;
        string prefix;
        vector<Diagnostic::Related> chain;
    };
    vector<GlobalShrink> globalshrinks;
    void NoteGlobalShrink(Node *at, const string &prefix, VarDef *vd, TypeExpr *bound);
    [[noreturn]] void ThreadIndexError(Node *at, TypeExpr *t);
    void CheckGlobalShrinks();
    void CheckLinkReuse();
    bool ZeroIsValue(TypeExpr *t);
    // Whether what a store record leads to may point into the array `arr`
    // of type `arrtype`: its stores followed through the containers they
    // copied and the calls that passed the parameter classes they name.
    struct GlobalReach {
        TypeCheck &tc;
        VarDef *arr;
        TypeExpr *arrtype;
        const map<VarDef *, vector<size_t>> &bycontainer;
        set<VarDef *> held;
        set<tuple<VarDef *, bool, bool, bool>> rooted;
        bool Fits(TypeExpr *pointee, bool byteview);
        bool Root(VarDef *r, bool exact, VarDef *from, TypeExpr *pointee, bool byteview);
        bool Class(VarDef *cr, bool exact, TypeExpr *pointee, bool byteview);
        bool Holds(VarDef *x, Line *where = nullptr);
        bool Event(const StoreEvent &e);
        bool Covered(VarDef *src, VarDef *root, bool exact);
    };
    bool GrowOnlyTail(TypeExpr *t);
    bool RefsBesideTail(TypeExpr *t);
    bool IsGrowOnlyRootVar(VarDef *r);
    void RefPointees(TypeExpr *t, vector<TypeExpr *> &out);
    void RefSlots(TypeExpr *t, vector<pair<TypeExpr *, bool>> &out);
    VarDef *HolderRootOf(const Val &v);
    Roots ClassArgRoots(TypeExpr *pt, const Val &v);

    string ExprStr(Node *n) {
        string s;
        dumpwritten = true;
        n->Dump(s, 0);
        dumpwritten = false;
        return s;
    }

    void CheckShrinkHolders(Node *at, const string &op, VarDef *root, const string &what,
                            TypeExpr *bound = nullptr, UsedAfterCache *liveness = nullptr);
    // Records an event on root for callers: globals and captured owners
    // remain external roots (`external` gets the specialization they are
    // external to), while a specialization's parameter roots map at calls
    // (`param` gets it and the parameter's index).
    template <typename P, typename X> void NoteRootEvent(VarDef *root, P param, X external);
    void NoteShrink(VarDef *root, TypeExpr *bound = nullptr,
                    ShrinkBalance balance = SB_UNBALANCED, bool projected = false);
    void ShrinkGrowShrink(Node *at, const string &op, VarDef *root, const string &what,
                          TypeExpr *bound = nullptr, ShrinkBalance balance = SB_UNBALANCED,
                          UsedAfterCache *liveness = nullptr);
    bool ResizesToMark(Node *recv, Node *len);
    bool SamePath(Node *a, Node *b);
    void CheckCursorBound(SliceExpr *se, TypeExpr *seqtype);
    // An array a shrink may free (§5.1, §5.2): the one in root's own storage,
    // or, where root cannot hold one, one its storage leads to through the
    // references it holds (`bound`: root only bounds that array's lifetime).
    // `viaclass`: only where the storage behind a parameter's class of the
    // activation leads, which the class's own target, a bound, records for
    // the call sites (`classbound`).
    struct ShrinkTarget {
        VarDef *root = nullptr;
        bool bound = false;
        bool viaclass = false;
        bool projected = false;
    };
    vector<ShrinkTarget> ShrinkTargets(const Roots &roots, TypeExpr *arr, bool slots = false,
                                       bool classbound = false);
    string TargetStr(const ShrinkTarget &t);
    void ShrinkThrough(Node *at, const string &verb, const string &recv, const Roots &roots,
                       TypeExpr *arr, ShrinkBalance balance = SB_UNBALANCED);
    // `argnodes`: the argument expressions, aligned with argvals, which say
    // what part of the caller's holders a callee's kills empty (Kill); null
    // for an argument that is no expression of the call's.
    void ApplyCalleeShrinks(Node *at, FnSpec *spec, vector<Val> &argvals, string_view name,
                            const vector<Node *> &argnodes);
    // A shrink's scan sees the views of the activation only, and takes a
    // parameter's class for an array of its own: whether an argument was a
    // view of the shrunk array, or the shrunk array one the activation's
    // views point into, is its callers' to judge, from the pairs a
    // specialization records (FnRecord::liveshrinks).
    bool IsClassRoot(VarDef *v) {
        return v && !v->type && !v->isglobal && !IsTemp(v);
    }
    // Whether v is a reference or slice variable, whose binding says what it
    // holds. A root struct's field of such a type has a variable that is
    // never bound (RootComponent): its record of stores says it, as any
    // holder's does.
    bool IsBoundVar(VarDef *v) {
        return v && v->type && IsRefOrSlice(v->type) && !v->componentowner;
    }
    // Whether arr may be storage at r's depth or outside it, which an inexact
    // root r bounds. A parameter's class stands for the callers' storage,
    // which none of this activation's own variables is, though a
    // temporary's class is as deep as the activation's outermost scope
    // (ClassDepth).
    bool WithinDepth(VarDef *arr, VarDef *r) {
        if (IsClassRoot(r) && arr->ownerspec && arr->ownerspec == frames.back().spec)
            return false;
        return Depth(arr) <= Depth(r);
    }
    // Whether local v is one the body being checked names in a frame on the
    // compile-time path: its own, or one it is lexically nested in, as a
    // nested function's or a function value's body is (§7.5, §7.6).
    bool OuterLocal(VarDef *v) {
        auto d = Depth(v) - 1;
        if (d < 0 || d >= (int)scopes.size()) return false;
        auto vf = FrameOfScope(d);
        return frames[vf].spec == v->ownerspec && NamesFrame((int)frames.size() - 1, vf);
    }
    bool CallersJudge(VarDef *r, VarDef *root);
    void NoteLiveViews(Node *at, const string &prefix, VarDef *root, const string &what,
                       bool growonly, TypeExpr *bound, UsedAfterCache *liveness = nullptr);
    // A view still used after a shrink (NoteLiveViews), or one a callee's
    // pair leads to at a call (ApplyCalleeLiveShrinks): where it may point,
    // and at what.
    struct LiveView {
        Prov p;
        TypeExpr *pointee = nullptr;
        bool reached = false;    // What the value leads to, not the value.
        bool contents = false;   // What p's storage holds (LiveShrink::contents).
        bool inplace = false;    // A walk's (LiveShrink::inplace).
    };
    // The temporaries a call is handed, with where what each holds points
    // (TempContents).
    using TempHolds = vector<pair<VarDef *, Roots>>;
    void RecordedViews(VarDef *h, size_t from, TypeExpr *ht, vector<LiveView> &out,
                       set<VarDef *> &seen);
    void StoredViews(VarDef *r, bool exact, TypeExpr *pointee, bool sliceref, bool byteview,
                     TypeExpr *ht, vector<LiveView> &out, set<VarDef *> &seen);
    // `base`: the `let` reference or parameter p is the binding of, whose
    // kills of what it points at (Kill) leave what holds views into an
    // `arrtype` to the stores since.
    void HeldViews(const Prov &p, TypeExpr *held, bool isvar, vector<LiveView> &out,
                   const TempHolds *temps = nullptr, VarDef *base = nullptr,
                   TypeExpr *arrtype = nullptr);
    template<typename F> void EachHolderRoot(VarDef *holder, size_t from, F f);
    bool NoteLiveShrink(LiveShrink ls, FnSpec *current);
    void ApplyCalleeLiveShrinks(Node *at, FnSpec *spec, vector<Val> &argvals, string_view name);
    // A growth of the array rooted at root -- a push, an append, a pool
    // allocation, format, resize, a whole assignment -- by this body or by
    // a callee, or a shrink of it. A value built in place at a root's top or
    // slot is under construction while its expression runs (§1.3(4)): it is
    // checked against the growths and shrinks logged meanwhile
    // (CheckGrowsSince), and callers learn a body's growths as they learn
    // its shrinks.
    struct GrowEvent {
        Node *at = nullptr;
        VarDef *root = nullptr;
        bool exact = false;   // root is the array itself, not a bound on its lifetime.
        string what;
        bool shrink = false;
        // The type of the limited array, or of the resizable one
        // (SoleResizableIn), grown or shrunk, null where the checker cannot
        // tell.
        TypeExpr *arr = nullptr;
    };

    // The state of the body being checked, which a body checked inside it
    // (a call's, CheckSpecBodyOnce) starts afresh and hands back when it
    // ends, an error's throw included (BodyScope): the caller's statement
    // is its own, and the call site replays the body's effects against it
    // from the summary. A function value's body is checked in its call's
    // statement and keeps it (CheckFunValCall).
    struct BodyState {
        // The node being checked and every node it is nested in (PathEntry).
        vector<PathEntry> nodepath;
        // The argument print, str or format is rendering, and as which
        // builtin: its views stay live while its parts' format overloads run,
        // and so does where it lies (`renderwhere`) unless an overload takes
        // it whole.
        Node *renderarg = nullptr;
        Node *renderwhere = nullptr;
        const char *rendering = nullptr;
        // The parts of it the rendering is walking in place, outermost
        // first, each as where it lies: a variable-mode ADT, whose tag it
        // reads once, and an array of a size not fixed, whose count it reads
        // once (RenderLoc), before rendering the parts they cover. A shrink
        // of the storage one lies in may free the elements, or, as a whole
        // assignment rebuilds every variable-size part of a resizable value,
        // replace the variant or the count, so each stays held until its
        // walk ends.
        vector<Val> renderwalks;
        // The passes of the loops open around the point being checked,
        // outermost first (LoopPass).
        vector<LoopPass> looppasses;
        // A pass's warnings are kept back until the loop's last pass, whose
        // warnings are the ones that stand (CheckLoopPasses), and so are
        // those of a construct's first check of its branches (CheckJoin).
        vector<Warning> pendingwarnings;
        int joinprobes = 0;
        // Every growth and shrink so far (GrowEvent): a value built in place
        // is checked against those logged while its expression ran
        // (CheckGrowsSince).
        vector<GrowEvent> growlog;
        // The parts of holders emptied on every path here (Kill), part of
        // the flow state, which a branch joins and a loop's head takes.
        vector<Kill> kills;
        // What is filled of the locals not assigned yet, part of the flow
        // state too, and the loops open here whose binder an index into one
        // may count by (typecheck_fill.h).
        vector<Fill> fills;
        vector<FillLoop> fillloops;
        // The identifier that may name a local not assigned yet: the start of
        // a path being assigned, or of one read where it is filled.
        Ident *filledroot = nullptr;
        // The linear values made so far that nothing has taken over yet: a
        // call's result, a literal (NoteLinearFresh). One left when its
        // statement ends was dropped (NoLinearDropped).
        vector<Node *> linearfresh;
    };
    BodyState cur;
    // The states of the bodies being checked around this one, outermost
    // first: the callers' on the compile-time call path.
    vector<BodyState *> outerbodies;
    BodyState &StateOf(int fi) {
        auto b = frames[fi].bodyidx;
        return b < (int)outerbodies.size() ? *outerbodies[b] : cur;
    }
    // A statement's non-fixed-size temporaries, which a call into a
    // recursive cycle may not be made across (§7.8): NoteTemp marks the
    // nodes whose values are one, FindTemp finds one in what an operand
    // evaluated, and JoinCycle asks each frame on the call path.
    void NoteTemp(Node *n, const Val &v, int cyclecalls);
    Node *FindTemp(Node *n, bool self = true);
    void CycleCallTemps(int fi, Node *callnode);
    void CycleCallResult(FnSpec *spec, Node *callnode);
    bool BuiltInPlace(int fi, int k, const vector<TypeExpr *> &rets);
    bool LandsAs(TypeExpr *from, TypeExpr *to);
    bool LandsInPlace(Node *n);
    void HoldLocal(int fi, VarDef *v, string error);
    void ResultLocals(FnSpec *spec, Frame &f);
    // A fresh body state for the extent of a scope; the enclosing one
    // returns when it ends.
    struct BodyScope {
        TypeCheck &tc;
        BodyState saved;
        BodyScope(TypeCheck &t) : tc(t) {
            std::swap(tc.cur, saved);
            tc.outerbodies.push_back(&saved);
        }
        ~BodyScope() {
            tc.outerbodies.pop_back();
            std::swap(tc.cur, saved);
        }
    };
    // Each takes the type of the storage grown, shrunk or built in.
    void NoteGrow(Node *at, const Roots &roots, const string &what, TypeExpr *t);
    void NoteShrinkEvent(Node *at, VarDef *root, TypeExpr *bound, const string &what,
                         TypeExpr *t);
    void CheckGrowsSince(size_t base, const Roots &built, const string &what, TypeExpr *t);
    // The type of the one resizable array a value of type t holds (§1.3,
    // §3.4), where every value of t holds one of the same type: null where
    // there is none, or a variable ADT's variants hold different ones.
    TypeExpr *SoleResizableIn(TypeExpr *t);
    void ApplyCalleeGrows(Node *at, FnSpec *spec, vector<Val> &argvals, string_view name);
    // Whether an element pushed into, or allocated in, an array of `elem`
    // is built in place at its slot, as codegen builds it (ElemValue): a
    // variable-size one, or a fixed one holding relative references of
    // either form, since a self-relative offset measures from where the
    // element lives and an `in pool` `self` is its position in the pool. A
    // relative-reference element is the plain reference it encodes,
    // evaluated before the slot is claimed.
    bool BuiltInPlace(TypeExpr *elem);
    // The array an array literal appended to an array of `elem` is: the run
    // of elements it adds (§4.2).
    TypeExpr *AppendedRun(TypeExpr *elem, ArrayLit *al);
    // The elements any other source `av` adds to receiver `rv`, which are
    // copies of its own.
    void AppendedCopies(Node *an, const Val &av, TypeExpr *elem, const Val &rv);
    // Whether two roots may name one array: no, yes, or only the call
    // sites can tell (two parameter classes of one activation, settled by
    // ResolveGrowConflicts once every call site has been seen).
    enum Alias { AL_NO, AL_YES, AL_DEFER };
    Alias MayAliasRoots(VarDef *a, bool aexact, VarDef *b, bool bexact);
    Alias MayAliasRoots(VarDef *a, bool aexact, VarDef *b, bool bexact, FnSpec *current);
    // A growth of, or a use of (CheckBuiltUses), a root the call sites have
    // to tell apart from the one under construction.
    struct GrowConflict {
        Node *at = nullptr;
        FnSpec *spec = nullptr;
        VarDef *grown = nullptr;
        VarDef *built = nullptr;
        string msg;
    };
    vector<GrowConflict> growconflicts;
    // The right-hand side of a whole assignment runs while the array's new
    // contents are built over its old ones (§4.4), so nothing it runs may
    // use the array: name it, or a reference to it, directly or in a
    // function it calls. The location assigned is `lval`, of type `target`.
    void CheckBuiltUses(Node *rhs, Node *lval, TypeExpr *target, const Roots &built,
                        TypeExpr *arr);
    Alias ReachesBuilt(VarDef *v, int field, const RootAlt &built, Node *lval, TypeExpr *target,
                       TypeExpr *arr, VarDef *&root);
    Alias OwnsBuilt(const RootAlt &owner, TypeExpr *ot, int field, const RootAlt &built,
                    Node *lval, TypeExpr *target);
    bool MayHoldBuilt(TypeExpr *y, Node *lval, TypeExpr *target);
    template<typename F, typename G> void EachUse(Node *n, F named, G called);
    bool FieldsApart(Node *use, Node *lval, TypeExpr *target);
    bool NamedOutside(FnSpec *spec, vector<VarDef *> &out);
    // Its results for callees whose bodies were all checked, which no
    // later check changes.
    map<FnSpec *, vector<VarDef *>> namedoutside;
    // `fill`: a resize's fill value (Dest::fill).
    void ElemArg(Node *&n, TypeExpr *elem, Val &rv, bool fill = false);

    // ------------------------------------------------------------------
    // Calling a function value F(a): the body is cloned and checked inline
    // in the lexical environment it was written in (§7.6).

    Val CheckFunValCall(Call *c, const FnValBind &fb, TypeExpr *expected);
    TypeExpr *SubstEnv(TypeExpr *t, FnSpec *env);

    // ------------------------------------------------------------------
    // The driver: globals in order, then main, then thread entry points.

    // The checker's state at a root's entry, which the root's check returns
    // to where it ends on an error (CheckRoot): what the check had opened
    // by then is closed again -- the frames, scopes, variables and nested
    // functions past the root's own, the body state, a type build in
    // progress -- the globals' flow is as it was, and the specializations
    // whose checks were in progress are marked failed (FnSpec::failed), as
    // are the struct and enum instances whose builds were
    // (StructInst::failed). What the root recorded for the whole-program
    // fixups stays: it is what checked code did, and a specialization or
    // an instance that completed is sound and reused as any other.
    struct Checkpoint {
        TypeCheck &tc;
        size_t frames, scopes, vars, localfns, blockpos, outerbodies, cyclerounds, typechain,
               laterpointees, fnspecs, structinsts, enuminsts;
        int typesbuilding, deferbodies;
        RecursiveBuild recursing;
        BodyState cur;
        struct GlobalFlow { VarDef *v; bool assigned, maybeassigned; TypeExpr *narrowed; };
        vector<GlobalFlow> globals;
        Checkpoint(TypeCheck &t)
            : tc(t), frames(t.frames.size()), scopes(t.scopes.size()), vars(t.vars.size()),
              localfns(t.localfns.size()), blockpos(t.blockpos.size()),
              outerbodies(t.outerbodies.size()), cyclerounds(t.cyclerounds.size()),
              typechain(t.typechain.size()), laterpointees(t.laterpointees.size()),
              fnspecs(t.ast.fnspecs.size()), structinsts(t.ast.structinsts.size()),
              enuminsts(t.ast.enuminsts.size()), typesbuilding(t.typesbuilding),
              deferbodies(t.deferbodies), recursing(t.recursing), cur(t.cur) {
            for (auto g : tc.ast.globals)
                for (auto v : g->defs) globals.push_back({ v, v->assigned, v->maybeassigned, v->narrowed });
        }
        void Restore() {
            tc.frames.resize(frames);
            tc.scopes.resize(scopes);
            tc.vars.resize(vars);
            tc.localfns.resize(localfns);
            tc.blockpos.resize(blockpos);
            tc.outerbodies.resize(outerbodies);
            tc.cyclerounds.resize(cyclerounds);
            tc.typechain.resize(typechain);
            tc.laterpointees.resize(laterpointees);
            tc.typesbuilding = typesbuilding;
            tc.recursing = recursing;
            tc.deferbodies = deferbodies;
            tc.cur = cur;
            tc.reachable = true;
            tc.fitnode = nullptr;
            tc.lastcallrets.clear();
            for (auto i = fnspecs; i < tc.ast.fnspecs.size(); i++) {
                auto sp = tc.ast.fnspecs[i];
                if (!sp->inprogress) continue;
                sp->failed = true;
                sp->inprogress = false;
                sp->stale = false;
            }
            for (auto i = structinsts; i < tc.ast.structinsts.size(); i++)
                if (auto si = tc.ast.structinsts[i]; !si->validated || si->pending)
                    si->failed = true;
            for (auto i = enuminsts; i < tc.ast.enuminsts.size(); i++)
                if (auto ei = tc.ast.enuminsts[i]; !ei->validated || ei->pending)
                    ei->failed = true;
            for (auto &g : globals) {
                g.v->assigned = g.assigned;
                g.v->maybeassigned = g.maybeassigned;
                g.v->narrowed = g.narrowed;
            }
        }
    };

    // Checks one root of the program -- a global's initializer, main, a
    // thread entry, a function nothing reached, an export, a whole-program
    // fixup, an exemplar -- and goes on past its error: a CompileError is
    // reported (Ast::Report) unless `report` is off, an Abandoned is a
    // consequence of one reported before, and either returns the checker
    // to the root's entry (Checkpoint). Returns whether the root completed.
    template<typename F> bool CheckRoot(F f, bool report = true) {
        Checkpoint cp(*this);
        try {
            f();
            return true;
        } catch (CompileError &e) {
            if (report) ReportError(e);
        } catch (Abandoned &) {
        }
        cp.Restore();
        return false;
    }

    // One item of a whole-program fixup -- a literal argument, a growth
    // conflict, a shrink of a global array -- whose error ends that item
    // alone, so the fixup goes on to report the next one's. An item opens
    // no frame or scope, so nothing is left to restore. Items repeat where
    // the code they come from was checked more than once -- a call in each
    // specialization of the function it is in, or in each round of a cycle
    // -- and an error reported already is not reported again.
    set<string> itemerrors;
    template<typename F> void CheckItem(F f) {
        try {
            f();
        } catch (CompileError &e) {
            if (itemerrors.insert(e.msg).second) ReportError(e);
        } catch (Abandoned &) {
        }
    }

    void ReportError(const CompileError &e) {
        if (e.diags.empty()) {
            Diagnostic d;
            d.message = d.text = e.msg;
            ast.Report(d);
        }
        for (auto &d : e.diags) ast.Report(d);
    }

    // The globals whose initializer's check failed: unassigned for good,
    // and a use of one is a consequence of the error reported there
    // (RequireAssigned).
    set<VarDef *> failedglobals;

    TypeCheck(Ast &_ast, bool _library, bool _nomain, GlobalViews &views)
        : ast(_ast), library(_library), nomain(_nomain), globalviews(views), hasbyteviews(!views.empty()) {
        // A checked program records values for about two thirds as many
        // nodes as it parsed to, clones included, so this is the size the
        // table grows to anyway.
        nodevals.reserve(ast.allnodes.size());
        temproot = ast.NewVarDef();
        temproot->name = "<temporary>";
        temproot->istemp = true;
        temproot->depth = INT32_MAX;
        fntype = ast.NewType(TY_FN, Line {});
        fntype->fn = ast.NewDetail<TypeFn>();
        u8slice = ast.SliceOf(ast.inttypes[IS_U8], Line {});
        cu8slice = ast.SliceOf(ast.inttypes[IS_U8], Line {});
        cu8slice->cq = true;
        nulltype = ast.RefTo(ast.voidtype, Line {}, true);
        Frame f;
        frames.push_back(f);
        // Global VarDefs exist up front so names resolve in any order; reads
        // before their initializer ran are caught by the assigned flag.
        int globalindex = 0;
        for (auto g : ast.globals) {
            for (auto name : g->names) {
                auto vd = ast.NewVarDef();
                vd->name = name;
                vd->line = g->line;
                vd->isvar = g->isvar;
                vd->isglobal = true;
                vd->globalindex = globalindex++;
                vd->reusable = g->reusable;
                g->defs.push_back(vd);
            }
        }
        ResolvePools();
        ResolveIndexTypes();
        // Validate all non-generic type declarations up front: clearer errors
        // than at first use, and unused decls get checked too.
        for (auto st : ast.structs)
            if (st->generics.empty()) GetStructInst(ast.StructOf(st, {}, st->line));
        for (auto en : ast.enums)
            if (en->generics.empty()) GetEnumInst(ast.EnumOf(en, {}, true, en->line));
        // And the sizes in every function's signature, for its parameters' and
        // type parameters' names, and in every generic type's fields.
        for (auto sf : ast.functions) SignatureNames(sf->params, sf->rets, sf->generics);
        for (auto st : ast.structs)
            for (auto &fld : st->fields)
                if (fld.type) TypeParamSizes(fld.type, st->generics);
        for (auto en : ast.enums)
            for (auto &v : en->variants)
                for (auto &fld : v.fields)
                    if (fld.type) TypeParamSizes(fld.type, en->generics);
        CheckRoots();
    }

    // The bodies of the thread entry points made since the last call. Each is
    // a root of its own: a worker runs as a program of its own (§11.2), so no
    // call around its spawn encloses it, whether as the target of a `return
    // from` or as part of a recursive cycle. A body checked here may spawn
    // further workers.
    void CheckSpawned() {
        for (size_t i = 0; i < spawned.size(); i++) {
            auto entry = spawned[i];
            CheckRoot([&] { CheckSpecBody(entry.first, nullptr, entry.second); });
        }
        spawned.clear();
    }

    // The roots, each checked past the others' errors (CheckRoot): the
    // globals' initializers in order, main, the thread entry points, the
    // functions nothing reached, the exports, then the whole-program
    // fixups, whose items are each checked past the others' (CheckItem). An
    // error ends the root it is in, and costs the program the diagnostics of
    // the code that root reached after it; the rest is checked as if the
    // root had completed.
    void CheckRoots() {
        for (auto g : ast.globals) {
            auto checked = CheckRoot([&] { CheckVarDecl(g, true); });
            // A worker copies the globals when it is spawned (§11.2), so one
            // this initializer spawns may read only those before g.
            for (auto d : g->defs) d->assigned = d->maybeassigned = false;
            CheckSpawned();
            if (checked) {
                for (auto d : g->defs) d->assigned = d->maybeassigned = true;
            } else {
                for (auto d : g->defs) failedglobals.insert(d);
            }
        }
        // The frames the globals' types named are laid out now that a body
        // may name any global.
        globalsdone = true;
        CheckRoot([&] { SettlePending(); });
        ValidateNamedComponents();
        // Concrete ones only; a pointee still spelled with a type parameter
        // gets here again once a specialization substitutes it. Checking a
        // pool can allocate loaded types and reallocate ast.alltypes.
        for (size_t i = 0, n = ast.alltypes.size(); i < n; i++) {
            auto t = ast.alltypes[i];
            if (t->kind == TY_REF && t->ref->pool && !HasGenerics(t->ref->sub)) ValidatePool(t);
            if (IsIndexT(t)) ValidateIndexType(t);
        }
        auto mainsf = ast.MainFunction();
        if (!mainsf && !library && !(nomain && !ast.DeclaresMain()))
            throw CompileError { "program needs exactly one global fn main()" };
        if (mainsf && !mainsf->brokensig) {
            CheckRoot([&] {
                if (!mainsf->params.empty() || mainsf->has_rets || !mainsf->generics.empty() ||
                    mainsf->isthread || mainsf->iscoro)
                    Error(mainsf->line, "fn main() takes no parameters and returns nothing");
                auto mainspec = ast.NewFnSpec();
                mainspec->sf = mainsf;
                mainsf->specs.push_back(mainspec);
                CheckSpecBody(mainspec, nullptr, mainsf->line);
            });
        }
        // The thread entry points main spawned, and any no spawn reached.
        for (size_t i = 0; i < ast.functions.size(); i++) {
            auto sf = ast.functions[i];
            if (sf->isthread) CheckRoot([&] { EnsureThreadSpec(sf, sf->line); });
        }
        CheckSpawned();
        // NOTE: in this compilation model, code no call reaches would never be
        // typechecked at all. That is right for generic functions (they need a
        // caller's types), but silently skipping plain dead code makes for a
        // confusing experience, so leftover non-generic functions are checked
        // standalone here with permissive assumptions (every reference, slice
        // or holder parameter rooted at a global of its own, writable,
        // reusable where it could be).
        // Errors these produce are real; a lack of errors is weaker than for
        // reached code, since no call-site facts were available.
        // The standard library and fetched packages are left out: what is
        // wrong in a part of them the program does not use is not its
        // author's to fix, and checking it all takes longer than checking a
        // small program. The language server shows their types, so there
        // they are checked.
        for (size_t i = 0; i < ast.functions.size(); i++) {
            auto sf = ast.functions[i];
            auto file = sf->line.fileidx;
            if (!ast.exemplars && (ast.StdlibFile(file) || ast.FetchedOrBuiltinFile(file))) continue;
            CheckRoot([&] { CheckUnreached(sf); });
        }
        auto exportcount = 0;
        for (auto sf : ast.functions) {
            if (!sf->isexport) continue;
            exportcount++;
            CheckRoot([&] { CheckExport(sf); });
        }
        // Thread programs may not touch globals: that would be shared mutable
        // memory between programs (§11.2). Check every specialization,
        // including generic workers spawned from unreached or exported code.
        for (auto sf : ast.functions)
            if (sf->isthread)
                for (auto sp : sf->specs)
                    if (!sp->failed) CheckRoot([&] { CheckThreadGlobals(sp); });
        if (library && !exportcount)
            throw CompileError { "--header and --shared require at least one export fn" };
        FinishFrames();
        // A function can supply a global array's first element. Globals
        // have no block exit, so check them once all roots have been seen.
        if (ast.errors.empty())
            for (auto g : ast.globals)
                for (auto d : g->defs) CheckItem([&] { CheckArrayInferred(d); });
        CheckRoot([&] { CheckGlobalShrinks(); });
        CheckRoot([&] { CheckLinkReuse(); });
        CheckRoot([&] { SettleParamRootExactness(); });
        CheckRoot([&] { ResolveGrowConflicts(); });
        CheckRoot([&] { VerifyLiterals(); });
        CheckRoot([&] { ReportRedundantCasts(); });
        CheckRoot([&] { ReportUnsentQueues(); });
        CheckRoot([&] { CheckDefers(); });
        if (hasbyteviews) {
            auto collect = [&](auto &&self, VarDef *v, int index) -> void {
                if (v->contentbyteview || v->ref.byteview)
                    globalviews.emplace(index, string(v->name));
                for (auto c : v->components) if (c) self(self, c, index);
            };
            for (auto g : ast.globals)
                for (auto v : g->defs) collect(collect, v, v->globalindex);
        }
        if (ast.exemplars) CheckExemplars();
    }

    // Two parameter classes of one activation are one array where some
    // call site passes the same array to both, which a class that is
    // concrete and exact at every call site rules out (SettleParamRootExactness).
    void ResolveGrowConflicts() {
        for (auto &gc : growconflicts) {
            auto distinct = [&](VarDef *cr) {
                auto found = false;
                for (size_t i = 0; gc.spec && i < gc.spec->params.size() &&
                                   i < gc.spec->roots.size(); i++) {
                    if (!ProjectedFrom(cr, gc.spec->params[i]->ref.Root())) continue;
                    if (!gc.spec->roots[i].concrete || !gc.spec->roots[i].exact) return false;
                    found = true;
                }
                return found;
            };
            if (!distinct(gc.grown) || !distinct(gc.built))
                CheckItem([&] { Error(gc.at, gc.msg); });
        }
    }

    // Checking is over, so every call site of every specialization has been
    // seen. A root class named one array inside its body whatever the call
    // site (GetOrCreateSpec keeps an inexactly rooted argument out of every
    // other argument's class), but *which* array only a call site knows, and
    // the later passes ask that question instead: whether two classes are two
    // arrays. Record the answer where they read it.
    void SettleParamRootExactness() {
        for (auto spec : ast.fnspecs) {
            for (size_t i = 0; i < spec->params.size() && i < spec->argtypes.size(); i++) {
                auto t = spec->argtypes[i];
                if (!IsRefOrSlice(t)) continue;
                if (!spec->roots[i].exact) spec->params[i]->ref.Weaken();
            }
        }
        // A class passed on is concrete only while the parameter it stands for
        // is both concrete and exact: two classes of a parameter that was
        // inexactly rooted at some call may be one array there. Calls that
        // pass classes around a cycle keep what the cycle's entry calls
        // establish, so this removes facts until none changes.
        for (auto changed = true; changed;) {
            changed = false;
            for (auto spec : ast.fnspecs)
                for (auto &ra : spec->roots)
                    for (auto [p, j] : ra.via)
                        if (ra.concrete && (j >= (int)p->roots.size() || !p->roots[j].concrete ||
                                            !p->roots[j].exact)) {
                            ra.concrete = false;
                            changed = true;
                        }
        }
    }

    void CheckUnreached(SFunction *sf) {
        // A coroutine is checked as its resume function, declared beside
        // it, whose layout check alone (SettleFrame) is no check of the body
        // for a frame some code holds.
        auto checked = false;
        for (auto sp : sf->specs) checked = checked || !sp->layoutcheck;
        if (checked || sf->isthread || sf->isnested || sf->brokensig) return;
        if (sf->IsGeneric() || sf->iscoro) return;
        auto spec = ast.NewFnSpec();
        spec->sf = sf;
        for (auto &p : sf->params) spec->argtypes.push_back(Subst(p.type));
        CheckStandalone(spec);
    }

    // The language server's exemplar checks (Ast::exemplars), after every
    // root that reports: each top-level function with type parameters or
    // untyped parameters that no root specialized is checked once, with each
    // of them bound to an opaque type of its own (TypeName::opaque), as
    // CheckUnreached checks a plain function. An exemplar's error ends it,
    // unreported, with what it annotated before kept for the server, and no
    // warning is given. A call in one makes specializations of its own
    // rather than merge its facts into a real root's (GetOrCreateSpec), and
    // what the exemplars made then leaves fnspecs and every function's
    // specs for Ast::exemplarspecs, so no later pass sees it.
    int exemplarbase = -1;    // The first specialization an exemplar made.
    void CheckExemplars() {
        vector<SFunction *> todo;
        for (auto sf : ast.functions) {
            if (!sf->specs.empty() || sf->isthread || sf->isnested || sf->isextern || !sf->body)
                continue;
            if (sf->iscoro || sf->coro) continue;
            if (sf->IsGeneric()) todo.push_back(sf);
        }
        if (todo.empty()) return;
        exemplarbase = (int)ast.fnspecs.size();
        FlagScope q(quiet, true);
        for (auto sf : todo) {
            auto from = ast.fnspecs.size();
            CheckRoot([&] { CheckExemplar(sf); }, false);
            for (auto i = from; i < ast.fnspecs.size(); i++) ast.fnspecs[i]->exemplar = sf;
        }
        for (auto sf : ast.functions)
            erase_if(sf->specs, [](FnSpec *sp) { return sp->exemplar != nullptr; });
        ast.exemplarspecs.assign(ast.fnspecs.begin() + exemplarbase, ast.fnspecs.end());
        ast.fnspecs.resize((size_t)exemplarbase);
    }

    // A concrete type equal only to itself, standing for whatever a call
    // would bind the parameter so named to. Operators, member accesses, and
    // calls no overload of takes it, on a value of one give opaque values
    // (CheckBinaryResult, ResolveMemberLValue, ResolveCall), and a cast its
    // target type; anything else asking more of it is an error.
    TypeExpr *OpaqueType(string_view name) {
        auto t = ast.NewType(TY_GENERIC, Line {});
        t->named = ast.NewDetail<TypeName>();
        t->named->name = name;
        t->named->opaque = true;
        return t;
    }
    // The one opaque type of what an exemplar cannot know: a member of an
    // opaque value, a call's result.
    TypeExpr *opaquemember = nullptr;
    TypeExpr *OpaqueMember() {
        if (!opaquemember) opaquemember = OpaqueType("?");
        return opaquemember;
    }

    void CheckExemplar(SFunction *sf) {
        // A size is not an opaque type; an arbitrary size would give the
        // editor false diagnostics. Analyze actual instantiations instead.
        for (auto &g : sf->generics) if (g.integer) return;
        auto spec = ast.NewFnSpec();
        spec->sf = sf;
        for (auto &g : sf->generics) spec->bindings.push_back({ g.name, OpaqueType(g.name) });
        WithBindings(spec->bindings, [&] {
            for (auto &p : sf->params)
                spec->argtypes.push_back(p.type ? Subst(p.type)
                                                : OpaqueType(ast.Intern(cat("type of ", p.name))));
        });
        CheckStandalone(spec);
    }

    // A function nothing calls, given the argument types `spec` has, is
    // checked as if the global initializers called it with a global of its
    // own for each reference, slice or holder parameter, made up here: a
    // class to itself at the globals' depth (RootArg's defaults), concrete
    // and exact, standing for that global (VarDef::classfrom). So the body
    // may shrink or grow the array apart from the others' and store its
    // references wherever a global's may go, inside a recursive cycle too. A
    // plain reference to the element type of a pool (§3.9), the one pool of
    // that type, is given a reference into that pool instead, as a call
    // building a linked structure there would pass, so the body may store it
    // in the pool's relative links; the parameters given one share its
    // class, as a call's would. The target of a `return from` may be missing:
    // it is for a call of the function to be within one (`uncalled`). No
    // such return leaves a coroutine's body, which SettleFrame checks here.
    void CheckStandalone(FnSpec *spec, Line at = {}) {
        auto sf = spec->sf;
        vector<Val> args(sf->params.size());
        auto classes = 0;
        // The pool a plain reference of type t points into, where exactly one
        // pool holds its pointee type.
        auto poolfor = [&](TypeExpr *t) -> VarDef * {
            if (t->kind != TY_REF || t->ref->lenstorage >= 0) return nullptr;
            VarDef *found = nullptr;
            for (auto g : poolglobals) {
                if (!g->type || !IsArrayKind(g->type, A_GROW) ||
                    !TypeEq(g->type->arr->sub, t->ref->sub))
                    continue;
                if (found) return nullptr;
                found = g;
            }
            for (auto g : poolowners) {
                if (!g->type || !TypeEq(g->type, t->ref->sub)) continue;
                if (found) return nullptr;
                found = g;
            }
            return found;
        };
        map<VarDef *, int> poolclasses;
        for (size_t i = 0; i < sf->params.size(); i++) {
            auto &p = sf->params[i];
            auto t = spec->argtypes[i];
            ValidateType(t, sf->line, VT_PARAM);
            RootArg ra;
            RootArg noview;
            noview.cls = -1;
            auto holder = !IsRefOrSlice(t) && HoldsPlainRef(t);
            if (auto pool = poolfor(t)) {
                auto &cls = poolclasses[pool];
                if (!cls) cls = ++classes;
                ra.cls = cls;
                ra.concrete = true;
                ra.writable = true;
                ra.pool = pool;
                vector<TypeExpr *> elems, open;
                ArrayElemsReached(t, elems, open);
                for (auto e : elems)
                    if (OneArrayOf(pool, e)) ra.onearray.push_back(e);
                args[i].Set(pool, true);
                spec->roots.push_back(ra);
                spec->views.push_back(noview);
                continue;
            }
            if (IsRefOrSlice(t) || holder) {
                ra.cls = ++classes;
                ra.concrete = true;
                auto g = ast.NewVarDef();
                g->name = p.name;
                g->isglobal = true;
                args[i].Set(g, true);
            }
            if (IsRefOrSlice(t)) {
                ra.writable = true;
                if (CarriesPool(t) && ClassOf(t->ref->sub->arr->sub) == SC_FIXED)
                    ra.reusable = RU_SLOTS | RU_SLICES;
                // Its class's storage is a value of the type it refers to.
                if (t->kind == TY_REF) {
                    vector<TypeExpr *> elems, open;
                    ArrayElemsReached(t, elems, open);
                    for (auto e : elems)
                        if (ElemArrayPlaces(LoadType(t->ref->sub), e) == 1) ra.onearray.push_back(e);
                }
            } else if (holder) {
                // What it holds points into its class's array, as a literal's
                // references into one global would.
                ra.heldexact = !sf->isrec;
            }
            spec->roots.push_back(ra);
            spec->views.push_back(noview);
        }
        sf->specs.push_back(spec);
        FlagScope u(uncalled, !spec->layoutcheck);
        CheckSpecBody(spec, &args, at.line ? at : sf->line);
    }

    // A `let` global whose references all lead into static data, as a
    // string literal's do: a worker's copy of it views the same read-only
    // bytes, which no program can tell from a copy of its own (§11.2). A
    // `const` global is such data too, where it holds no references or
    // only such ones: no instance writes it once the globals are
    // initialized, before any worker exists (§1.2).
    bool StaticViewsOnly(VarDef *g, int depth = 0) {
        if (g->isvar) return false;
        if (Reaches(g->type, [](TypeExpr *t) { return IsRelRef(t); }))
            return false;
        auto statics = [&](const Roots &r) {
            return !r.unknown && r.All([&](const RootAlt &a) {
                if (!a.exact) return false;
                auto c = a.root;
                return !c || (c->isglobal && !c->isvar && c->type && c->type->cq &&
                              c != g && depth < 8 &&
                              (IsFlat(c->type) || StaticViewsOnly(c, depth + 1)));
            });
        };
        auto k = g->type->kind;
        return k == TY_REF || k == TY_SLICE ? statics(g->ref) : statics(g->contents);
    }

    // Walks a thread program's call graph: a worker's program has its own
    // copy of every global it uses, taken at spawn (§11.2), which a value
    // holding references into other storage cannot be.
    void CheckThreadGlobals(FnSpec *entry) {
        set<FnSpec *> seen;
        set<TypeExpr *> namedtypes;
        function<void(FnSpec *)> rec = [&](FnSpec *sp) {
            if (!sp || !sp->body || !seen.insert(sp).second) return;
            function<void(Node *)> walk = [&](Node *n) {
                if (!n) return;
                NodeNamedArrays(n, namedtypes, [&](VarDef *a, bool) {
                    if (auto owner = a->componentowner)
                        Error(n, cat("thread programs cannot copy root global ", owner->name,
                                     " (named by a type reached from thread_fn ", entry->sf->name,
                                     "); construct worker-local state instead"));
                });
                if (auto id = Is<Ident>(n)) {
                    auto g = id->vdef;
                    if (g && g->isglobal && g->type && ClassOf(g->type) == SC_ROOT)
                        Error(n, cat("thread programs cannot copy root global ", id->name,
                                     " (reached from thread_fn ", entry->sf->name,
                                     "); construct worker-local state instead"));
                    if (g && g->isglobal && g->type && !IsFlat(g->type) && !StaticViewsOnly(g))
                        Error(n, cat("thread programs may access only flat globals, and `let` "
                                     "globals whose references lead only to static data "
                                     "(§11.2): ", id->name, " holds references",
                                     g->isvar ? " and is a var" : "", " (reached from thread_fn ",
                                     entry->sf->name, ")"));
                }
                if (auto c = Is<Call>(n)) {
                    // A native layer that keeps one state for the process,
                    // or SDL's windowing, is main-thread only: its package
                    // says so in its sidecar (main_thread_only), and the
                    // error names the module the extern fn was declared in.
                    if (c->spec && c->spec->sf->isextern) {
                        auto fileidx = c->spec->sf->line.fileidx;
                        if (ast.packages[ast.filepkg[fileidx]].main_thread_only)
                            Error(n, cat(PathStem(ast.sources[fileidx].first),
                                         " runs on the main thread only: ", c->spec->sf->qname,
                                         " is reached from thread_fn ", entry->sf->name));
                    }
                    rec(c->spec);
                    for (auto d : c->dispatch) rec(d);
                    for (auto &fs : c->fmtspecs) rec(fs.second);
                }
                RunChildren(n, walk);
            };
            walk(sp->body);
        };
        rec(entry);
    }
};

// Specializations, including ones made by global initializers, depend on
// the views that may be read from globals. A later store can change their
// keys. Rebuild from the same source buffers in the same initialization
// order, preserving resolved imports and embedded inputs.
inline unique_ptr<Ast> ReparseForViews(Ast &old) {
    auto a = make_unique<Ast>();
    a->cancel = old.cancel;
    a->exemplars = old.exemplars;
    a->sources = std::move(old.sources);
    a->filepkg = std::move(old.filepkg);
    a->packages = std::move(old.packages);
    a->imports = std::move(old.imports);
    a->shaders = std::move(old.shaders);
    a->embeddedinputs = std::move(old.embeddedinputs);
    a->sink = [](const Diagnostic &) {};
    for (size_t i = 0; i < a->sources.size(); i++) {
        auto &[file, source] = a->sources[i];
        Parser(*a, file, *source, (int)i).ParseTop();
    }
    vector<size_t> order(a->sources.size());
    for (size_t i = 0; i < old.globals.size(); i++) order[old.globals[i]->line.fileidx] = i;
    std::stable_sort(a->globals.begin(), a->globals.end(), [&](VarDecl *x, VarDecl *y) {
        return order[x->line.fileidx] < order[y->line.fileidx];
    });
    ResolveTypeNames(*a);
    a->sink = std::move(old.sink);
    return a;
}

// Each additional round starts with at least one more marked global or
// component. A local view alone never needs a second check. Only the final
// round's diagnostics and specializations belong to the program.
inline Ast &TypeCheckProgram(unique_ptr<Ast> &tree, bool library, bool nomain,
                             const function<void()> &reindex = {}) {
    TypeCheck::GlobalViews views;
    for (;;) {
        auto count = views.size();
        vector<Diagnostic> diags;
        try {
            TypeCheck::Saved<decltype(tree->sink)> sink(tree->sink,
                [&](const Diagnostic &d) { diags.push_back(d); });
            TypeCheck tc(*tree, library, nomain, views);
        } catch (const CompileError &) {
            for (auto &d : diags) tree->Emit(d);
            throw;
        }
        if (views.size() == count || !tree->errors.empty()) {
            for (auto &d : diags) tree->Emit(d);
            return *tree;
        }
        tree = ReparseForViews(*tree);
        if (reindex) reindex();
    }
}

}  // namespace goose
