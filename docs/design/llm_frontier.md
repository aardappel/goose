# Claims the compiler checks and spends: Goose for machine authors and human reviewers

<details>
<summary>Table of contents</summary>

- [0. Summary](#0-summary)
- [1. The question](#1-the-question)
  - [1.1 What changes when the author is a machine](#11-what-changes-when-the-author-is-a-machine)
  - [1.2 Three axes, weighted](#12-three-axes-weighted)
  - [1.3 A proof is also an optimization](#13-a-proof-is-also-an-optimization)
- [2. What Goose already proves](#2-what-goose-already-proves)
  - [2.1 The prover](#21-the-prover)
  - [2.2 The claims](#22-the-claims)
  - [2.3 What it cannot state, and what it does not spend](#23-what-it-cannot-state-and-what-it-does-not-spend)
  - [2.4 What is left at run time, measured](#24-what-is-left-at-run-time-measured)
- [3. Correctness: a ladder of claims](#3-correctness-a-ladder-of-claims)
  - [3.1 Principles](#31-principles)
  - [3.2 Contracts in the fact language: `requires` and `ensures`](#32-contracts-in-the-fact-language-requires-and-ensures)
  - [3.3 `abortfree`: no runtime check of any kind](#33-abortfree-no-runtime-check-of-any-kind)
  - [3.4 Effects: `pure` and frames](#34-effects-pure-and-frames)
  - [3.5 Termination](#35-termination)
  - [3.6 The certificate](#36-the-certificate)
  - [3.7 What stays out](#37-what-stays-out)
  - [3.8 Prior art](#38-prior-art)
  - [3.9 What the LLM results say](#39-what-the-llm-results-say)
- [4. Speed: proofs the optimizer can spend](#4-speed-proofs-the-optimizer-can-spend)
  - [4.1 Distinct roots as `restrict`](#41-distinct-roots-as-restrict)
  - [4.2 Abort-free loops](#42-abort-free-loops)
  - [4.3 `par for`: shared-memory iteration, proven race-free](#43-par-for-shared-memory-iteration-proven-race-free)
  - [4.4 Explicit SIMD](#44-explicit-simd)
  - [4.5 The same bodies on a GPU](#45-the-same-bodies-on-a-gpu)
- [5. Safety: pools](#5-safety-pools)
  - [5.1 The hole that is left](#51-the-hole-that-is-left)
  - [5.2 Generations, as a library](#52-generations-as-a-library)
  - [5.3 Scoped allocations](#53-scoped-allocations)
  - [5.4 Owning handles: a free is a shrink](#54-owning-handles-a-free-is-a-shrink)
  - [5.5 Prior art](#55-prior-art)
- [6. The cost picture](#6-the-cost-picture)
- [7. Order](#7-order)
  - [7.1 Version 1: spend what is proven, and say it](#71-version-1-spend-what-is-proven-and-say-it)
  - [7.2 Version 2: claims in the signature](#72-version-2-claims-in-the-signature)
  - [7.3 Version 3: designs that need a note first](#73-version-3-designs-that-need-a-note-first)
  - [7.4 Not on the plan](#74-not-on-the-plan)
- [8. Open questions](#8-open-questions)
- [References](#references)

</details>

Research note, October 2026, revised December 2026 ahead of the
implementation. The question was where the next frontier lies for a
language that is written mostly by language models and reviewed by
people, along three axes: speed, safety and correctness. The answer
proposed here concentrates on correctness, because that is where Goose
has an unusual head start: it already proves things about programs in
every compile, it already lets a programmer demand that a proof succeed
(`checkfree`), and every proof it makes is also information its optimizer
spends. The note proposes to grow that into a small ladder of
compiler-checked *claims* that a reviewer can read in a signature, and to
spend the same proofs for speed (aliasing, vectorization, a parallel loop
that is race-free by proof) and for safety (pool handles that cannot leak).
Section 2 is the inventory of what exists, sections 3 to 5 are the
designs, section 6 is the cost picture, and section 7 the order to build
in.

**The December revision** does three things.

* **Two parts have been built, and have documents of their own.** The
  owning handles of [5.4](#54-owning-handles-a-free-is-a-shrink) are
  `linear` values, on master since December 2026:
  [ownership.md](ownership.md) is their design, and its
  [section 10](ownership.md#10-implementation-status) says what was built.
  The `par for` of
  [4.3](#43-par-for-shared-memory-iteration-proven-race-free) is `par for`
  and `simd for` on the `rfc-par-for` branch, which lands on master before
  any work below starts: [child_threads.md](child_threads.md) is their
  design and status. Both sections here are now short, and say only what
  those documents changed against this note and what they left for it.
* **The rest was measured.** A probe build of the compiler recorded every
  runtime check in every program of the repository, whether the prover
  discharges it, and why not; the benchmarks were rebuilt with every abort
  declared unreachable, to bound what further proofs can buy; and four of
  the proposals were prototyped far enough to count what they reach.
  [Section 2.4](#24-what-is-left-at-run-time-measured) has the numbers.
  They move the ranking: the speed that proofs still have to give is in
  loops the C compiler leaves scalar and in what it cannot hoist, not in
  the checks that remain, and the largest class of remaining checks is one
  that contracts cannot reach and types can.
* **Section 7 is a plan in three versions**, each item with the compiler
  code it touches, a size calibrated against features of the same shape
  that have landed, and the measurement that says it is done.

Syntax that is not built yet is still a placeholder. Version 2 has
`requires`, `ensures` and `abortfree` ([spec §7.17–7.19](../goose_spec.md)).
Whether to add `pure` is still open ([section 8](#8-open-questions)).

## 0. Summary

The thesis: **a claim is the unit of trust between a machine author and a
human reviewer**, and the claims worth having are the ones the compiler
checks with the analyses it already runs, states in the language itself,
and then spends on code generation. Goose had three in October:
`checkfree` (no bounds check left in this function), index types (`u32 in
nodes`: an integer that is in range wherever it is observed) and `assert`
(a fact the prover takes as given and a check the program keeps). It has
`linear` since (a handle released exactly once), and on the `rfc-par-for`
branch `distinct` parameters and loops whose iterations are checked to be
independent.

**What was measured** ([2.4](#24-what-is-left-at-run-time-measured)), in
four sentences that the plan follows:

* *The checks that remain cost an optimizing C compiler nothing.* With
  every abort in the benchmarks declared unreachable, the median benchmark
  moves by 0% under MSVC and by 2% the wrong way under clang. They do cost
  under TinyCC, where the pass as it stands is worth up to 31%.
* *What costs is what the C compiler is not told.* A stencil runs 1.8 to
  1.9 times faster under MSVC once its inner loop is asserted independent,
  which a prototype infers with no annotation; a call is hoisted out of a
  loop under clang, 58 times faster, by `restrict` on one parameter, where
  a `pure` attribute does nothing.
* *Most of the bounds checks that remain are out of the ladder's reach.*
  In the programs with real work 56% of them, and in the largest 93%,
  index an array that lives in a context struct passed by reference, more
  than half of those with an id that was read out of a field. A contract
  cannot carry a stored id; an index type can, and it can only name a
  global.
* *The claims are mostly true already, and unsaid.* In those programs 28%
  of the functions may not abort at all and 37% keep no bounds check,
  through everything they call; 2 of 760 declare it.

**The plan** ([section 7](#7-order)) is three versions, the first of them
built but for what [7.1](#71-version-1-spend-what-is-proven-and-say-it) lists as left.

1. **Version 1 spends what is proven and says it, with no new syntax.**
   A condition the facts prove, and the `assert` it removes. The report:
   per function, its abort set, its kept checks with reasons and remedies,
   its effects, its loops and the claims it would hold, as text, as JSON
   and as a code lens ([3.6](#36-the-certificate)). Loop independence
   inferred for loops nobody marked, and `restrict` from `distinct`
   ([4.1](#41-distinct-roots-as-restrict)). Call summaries that know a
   field from its struct and a growth from a shrink
   ([4.2](#42-abort-free-loops)). The remaining aborts judged where the
   facts suffice. And the idiom that makes index types apply to a context,
   documented, hinted and tried on the repository's largest program.
2. **Version 2 puts claims in signatures.** `requires`, an entry `assert`
   that every call is judged against, its check placed in the callee or at
   the calls by the compiler; `ensures`, proven at every return
   and never checked; `abortfree`, the claim that the abort set is empty
   ([3.2](#32-contracts-in-the-fact-language-requires-and-ensures),
   [3.3](#33-abortfree-no-runtime-check-of-any-kind)); and `pure` as a
   pin of the inferred effects, if wanted
   ([3.4](#34-effects-pure-and-frames)).
   Built beside it: a check that can only fail is a compile error, and a
   report can be compared with an earlier one for what an edit lost
   ([7.2](#72-version-2-claims-in-the-signature)).
3. **Version 3 is designs that need a note first**: types that name an
   array that is not a global, for indices, links and stored handles
   alike; facts guarded by a boolean; proven disjointness for marked
   loops; termination as a claim; SIMD types and GPU kernels. One item
   left this list in December: masked lanes for `simd for`, which were
   built first and work ([4.4](#44-explicit-simd)).

Built since October, and now documented elsewhere: `par for` and
`simd for` ([4.3](#43-par-for-shared-memory-iteration-proven-race-free),
[child_threads.md](child_threads.md)) and owning handles as `linear`
values ([5.4](#54-owning-handles-a-free-is-a-shrink),
[ownership.md](ownership.md)).

Not proposed: an SMT solver, quantifiers over array contents, ghost code,
a proof language beside the programming language, or general refinement
types. Section [3.7](#37-what-stays-out) says why.

## 1. The question

### 1.1 What changes when the author is a machine

Goose was designed around a trade: more rules at compile time (which
array kind, where a value lives, no reference outliving its root, no
growable local across a recursive call) for speed and safety with no
annotations. Rust made a similar trade with its borrow checker. Both were
questioned on effort: does the programmer's time spent satisfying the
checker pay for itself? When the programmer is a language model, the
answer changes. A model iterates against a compiler at machine speed, and
a rejection with a precise message is cheap for it. What it costs instead
is attention from the person who reviews the result, and that person
cannot read every line at the speed the model writes them.

So the economics invert. Annotations that were "too much to ask" of a
human author are cheap to write, and the scarce resource becomes
*reviewability*: how much a reader can trust per minute of reading. Three
things follow for a language:

* **The unit of review is the claim, not the line.** A reviewer reads a
  signature and its claims ("cannot abort", "writes only `dst`", "returns
  an index of `xs`"), and the compiler's confirmation that each holds.
  The claims have to be in the source, next to the code, in the language's
  own terms, and checked on every compile, or they are comments.
* **Specifications become the new source of error.** A claim the model
  wrote can be wrong (too weak to matter, or stating the wrong property).
  So claims should be small, local to one function, and readable at a
  glance; a twenty-line postcondition is as hard to review as the code it
  describes. The claims that pay are the ones whose *meaning* is obvious
  and whose *truth* is hard to establish by eye.
* **The feedback loop must be deterministic and specific.** A model that
  iterates against a prover needs the same verdict every run and a
  message that names the missing fact. Goose's bounds-check pass has this
  character already: it is sound, incomplete, deterministic, and
  `checkfree` errors say which bound it could not show and which `assert`
  would settle it. A solver that times out, or proves something on Tuesday
  and not on Wednesday, is the wrong tool for this loop
  ([3.9](#39-what-the-llm-results-say) has the evidence).

Goose is well placed for this because its compiler is already a prover
of an unusual kind. The lifetime rules make every reference's root
static, every call target is known, functions are specialized per root,
effects are summarized over the call graph, and the bounds-check pass
tracks linear facts flow-sensitively through the whole program. The
features in this note mostly *expose* that machinery as claims, and add to
it only where the exposure finds a gap.

### 1.2 Three axes, weighted

* **Speed.** Goose already runs ahead of C++ and safe Rust on its
  benchmarks ([bench/summary.md](../../bench/summary.md)) and leaves
  little on the table for scalar CPU code. In October what remained was
  put in three places: the C backend does not pass on what the checker
  knows about aliasing, loops with runtime checks in them are side-exit
  loops the C compiler will not vectorize or reorder freely, and
  parallelism across cores was only available through share-nothing
  workers that copy their inputs. The third is built
  ([4.3](#43-par-for-shared-memory-iteration-proven-race-free)). The
  first measures as the one that is left: a factor of 1.8 under MSVC and
  of 58 under clang, on different kernels
  ([4.1](#41-distinct-roots-as-restrict)). The second measures as nothing
  outside the loops the first is about: the checks that remain cost no
  time that can be found ([4.2](#42-abort-free-loops)). Explicit SIMD and
  GPU execution are real but narrower wins with a much larger surface;
  they come last.
* **Safety.** Goose is memory safe and race free already. The hole that
  was left is logical: a pool slot freed twice, never freed, or read
  through a stale handle gives the wrong value of the right type. It
  matters most for exactly the programs pools are for (editors, servers,
  games). The first two are compile errors since `linear` handles
  ([5.4](#54-owning-handles-a-free-is-a-shrink)); the stale read is open.
* **Correctness.** This is where the head start is, and where the largest
  share of this note goes. The ladder `assert` → `checkfree` already shows
  the shape: a fact the programmer states once, a proof the compiler
  makes, a guarantee the programmer can demand. The questions are which
  other properties can join that ladder without an SMT solver, and how
  the claims become visible.

### 1.3 A proof is also an optimization

A claim the compiler verifies is also a fact the compiler holds, and in
Goose that has always been the point of proving: the bounds-check pass
exists to remove checks, `assert` exists to give it facts, index types
exist to move a check to where data enters so that a loop runs without
one. The note keeps this coupling deliberately. Every claim below comes
with what the optimizer gets from it, and since December with a
measurement of how much, which for three rows is "nothing": those are
worth having for their first column alone.

| Claim | The reviewer learns | The compiler spends it on | Standing |
|---|---|---|---|
| `requires c` | the function's precondition, and at which calls it holds | entry facts the body could not get from an opaque caller, or inside a recursive cycle; the check, at each call that proves it, placed by the compiler | version 2 |
| `ensures c` | what the result and the lengths satisfy on return | result facts the caller never had: `xs[find(xs, k)]` without a check; length facts that survive a call the effect summary would otherwise kill | version 2 |
| `abortfree` | the function cannot fail | the checks, where the backend is TinyCC; under an optimizing C compiler nothing that can be measured; the admission rule of masked lanes and GPU kernels | version 2 |
| `pure` | what the function touches | nothing in C, which infers it; compile-time evaluation later | inferred on the branch; the pin is version 2 |
| `distinct`, and two variables being two arrays | two arrays cannot alias | an independence assertion on a loop; `restrict` on a slice parameter | the word is built; spending it is version 1 |
| termination | every loop and recursion is bounded | nothing | reported in version 1 |
| `simd for`, `par for` | iterations are independent | lanes and cores, and the program's meaning does not change | built, on the branch |
| `linear` | every handle is released exactly once | nothing yet: a pool that could compact needs the release to be a shrink | built |

## 2. What Goose already proves

This section is the inventory the rest builds on. Spec and implementation
references are in the [References](#references).

### 2.1 The prover

The bounds-check pass (spec §10.5, [implementation.md §5](../implementation.md#5-bounds-check-elimination))
is a flow-sensitive analysis over a **difference-constraint domain**: facts
of the form `l <= r + c` between *bases*, where a base is zero, an integer
variable, the length of a *place* (an array or slice location), or a
one-shot base for a value the operation itself bounds. A query asks for
the smallest provable `c`, answered by a shortest path over the fact
graph. Facts come from `if`, `while`, `guard`, `assert`, `match` arms, loop
headers, completed checks ("the program continues past `a[i]` only with
`0 <= i < len`"), completed `pop`s, exact length steps (`push`, `clear`,
`resize`), and the type of a value (a `u8` is below 256; a `u32 in a` is
below `len(a)`). Kills open a new *generation* of a base rather than
deleting facts, so what was known about an old length stays true of that
length, and a `push` bridges generations (`old <= new`) while a `pop` does
not. Loops get inferred invariants from a recording walk: a counter that
starts non-negative and only steps by constants keeps `i >= 0` and
`i <= len + c`; a `for` loop's step counters cannot gain on its index.

Across calls the pass is whole-program. Every call site records what it
proves about its arguments, and a specialization enters with the meet of
its sites once every site has been analyzed. Callees are summarized, not
assumed hostile: `ComputeEffects` computes for every specialization the
storage it may resize or overwrite (by parameter class, global or captured
local) and the integers it may write, to a fixpoint over the call graph,
and a call kills exactly what the summary names. Three things make this
unusually productive: a grow-only array shrinks only at operations the
pass sees, so a bound established before a `push` survives it; every
reference's root is static per specialization, so a call cannot reach
storage it has no path to; and an array has one type, so a growth through
a reference to one array leaves every array of another type alone.

The pass is required to be sound and allowed to be incomplete. Nothing
about a program's meaning depends on it, except whether a `checkfree`
function compiles, for which the spec fixes a core every implementation
must prove (spec §7.14). It is deterministic and runs in every build at
every optimization level, which is what lets `checkfree` be a language
rule rather than an optimization.

### 2.2 The claims

* **`assert(c)`** is a fact and a check. The check stays in every build;
  the fact feeds the prover from that point on. The idiom "state the
  lengths once at the top of a kernel" is how most hot loops become
  check-free today (implementation.md §9.1).
* **`checkfree fn`** demands that no bounds check, slice check, index-type
  conversion or pool `free(i)` check remains anywhere in the function's
  text after elimination, in every specialization, every `simd` version
  and every inlined copy. What it calls is judged where it runs inside it,
  so the guarantee is transitive. Its error names the check that remained and
  why, in the terms a programmer can act on: "nothing shows `u <
  dist.len`; `u` is a `u32 in nodes`, so `assert(dist.len >= nodes.len)`
  where neither changes after it would settle it". It changes nothing about
  what the program computes. The other aborts remain, and `assert` in
  particular is how a `checkfree` function states its preconditions once,
  outside its loops ([index_types.md §6](index_types.md#6-checkfree-functions)).
* **Index types** `uN in a` and `uN upto a` are refinement types of the
  narrowest useful kind: an integer below (or at most) the length of one
  named grow-only global array, which the type then pins against
  shrinking anywhere in the program. The invariant is established by one
  checked conversion and preserved by the type rules alone, with nothing
  for the prover to do except read the type (spec §3.11).
* **Lifetimes, writability, flatness, `const`** are claims of the type
  system that the checker proves per specialization with no annotation:
  no reference outlives its root, nothing writes through a read-only view,
  nothing but flat values crosses a queue. They are not the subject here
  except as the machinery the new claims reuse.
* **`linear`** values (since December 2026) are consumed exactly once: no
  copy and no drop, checked as a flow fact per variable. It is the first
  claim about what a program does with a value rather than about the value
  ([5.4](#54-owning-handles-a-free-is-a-shrink)).
* **On the `rfc-par-for` branch**, three more. A `distinct` parameter views
  storage that no other parameter of the call does, checked at every call.
  A loop marked `simd for` or `par for` has iterations that are
  independent, checked by structural rules. An `extern pure fn` is free of
  effects, on its declarer's word, and the effects of every function with
  a body are inferred
  ([4.3](#43-par-for-shared-memory-iteration-proven-race-free)).

### 2.3 What it cannot state, and what it does not spend

The gaps that the designs in sections 3 to 5 close. Two from the October
list are closed since: parallelism no longer has to copy
([4.3](#43-par-for-shared-memory-iteration-proven-race-free)), and pool
pairing is checked for the code that asks
([5.4](#54-owning-handles-a-free-is-a-shrink)). What is left, with three
that the measurements of [2.4](#24-what-is-left-at-run-time-measured)
added:

* **A call's result has no base.** A value returned by a call, like one
  read out of an array or a field, is an opaque one-shot value bounded
  only by its type. `xs[find(xs, k)]` keeps its check however `find` is
  written. Entry facts flow *into* a callee from its sites; nothing flows
  back out except the effect summary.
* **A callee in a recursive cycle gets no entry facts**, and neither does
  a thread entry or an `export fn`. Their preconditions have to be
  `assert`ed inside, which costs a check per call.
* **An `assert` the pass could prove still runs.** The pass takes an
  `assert`'s condition as a fact and never asks whether it had it already.
* **A call's summary has no direction and names no field.** It says that a
  callee may resize or overwrite what a parameter reaches. A callee that
  only pushes onto one array of a struct kills, in its caller, every
  length under that struct.
* **An index type names a global.** `u32 in nodes` needs `nodes` to be a
  global array or a field of a global root. An array that a program keeps
  in a context struct and hands around by reference cannot be named, and
  an index into it that is stored anywhere is a plain integer.
* **No disjunctions, no implications.** The domain cannot say
  `r == -1 || 0 <= r < n`. The usual Goose shape for "found or not" is a
  second `bool` result or a `T?`, so the fact that matters is conditional
  on a boolean, which the domain also cannot state.
* **No facts about array contents.** `∀k: 0 <= adj[k] < n` is not a fact
  the domain holds; index types are the answer for what is stored, and an
  analysis of content invariants was built, measured and dropped for
  producing no speedup (implementation.md §5.12). This note does not
  reopen that.
* **Distinctness is known and not passed on.** The pass knows that two
  variables are two arrays, and a `distinct` parameter says the same of a
  parameter. Outside a `simd for` the C backend emits nothing from either,
  and a C compiler that cannot see it leaves a loop scalar or a call
  inside a loop.
* **A check is a side exit.** A loop containing one has a path out that
  the C compiler must preserve in order, which blocks vectorization under
  MSVC outright and limits what clang may speculate. `checkfree` removes
  the bounds checks; division, capacity and `assert` remain.

### 2.4 What is left at run time, measured

**Method.** A probe build of the compiler records, while the bounds-check
pass judges a body, every runtime check that body will emit, whether the
facts at that point discharge it, and a reason code where they do not.
(It was the `rfc-par-for` tip of December 2026 with one patch of some 740
lines to the pass and the scripts that ran it, built to be thrown away and
not kept: the report of [section 7](#7-order) is what measures this from
now on.) Records are merged by source position, and a site counts as
discharged only where it is in every specialization and every inlined
copy. The probe ran at `-O2` over 1,069 programs: every test that is a
program (not the error fixtures, and not those that need the graphics,
audio and physics packages), every benchmark and every sample. *Programs with real work* below are the
benchmarks, the samples and `test/goose_in_goose`, a compiler in 14 files
and the largest program in the repository. The pass removes four of the
kinds today (index, slice, conversion, `pop`); for the others,
"discharged" is the probe's own judgement over the facts already there.
The counts are of sites in the source, not of executions.

| Check | All programs: sites | discharged | With real work: sites | discharged | Standard library: sites | discharged |
|---|---:|---:|---:|---:|---:|---:|
| index | 8,566 | 64% | 3,518 | 56% | 689 | 72% |
| slice | 2,165 | 63% | 595 | 42% | 120 | 44% |
| conversion into an index type | 80 | 63% | 9 | 78% | 0 | |
| `pop` on empty | 387 | 74% | 56 | 73% | 16 | 88% |
| `pop_n`, `resize` out of range | 291 | 76% | 117 | 63% | 18 | 89% |
| capacity of a limited array | 183 | 21% | 36 | 8% | 16 | 13% |
| division by zero | 877 | 81% | 358 | 81% | 95 | 92% |
| `assert` | 937 | 7% | 169 | 9% | 17 | 29% |
| `abort(msg)` | 365 | not judged | 90 | | 11 | |
| checks inside pool and other builtins | 358 | not judged | 33 | | 8 | |

**Where the bounds checks that remain are.** The probe classified each
kept index check by where its array is and where its index comes from.
In the programs with real work, 1,541 kept sites:

| The array is | share | The index is | share |
|---|---:|---|---:|
| a field of a struct behind a reference parameter | 56% | read out of a field or an element, directly or through a local | 42% |
| a local array | 17% | computed in the function (a counter, an expression, a constant) | 32% |
| a field of a local struct | 9% | the result of a call, directly or through a local | 13% |
| a global array or a field of a global | 8% | a parameter | 10% |
| a parameter | 5% | not classified | 2% |
| an element of another array, or not classified | 5% | | |

The first row is one program shape: a context struct that owns the arrays
(`ctx.nodes`, `ctx.tokens`, `ctx.types`, `ctx.symbols`), passed by
reference to every function, with ids into those arrays stored in each
other's elements. In `goose_in_goose` it was 93% of the 908 checks that
remained, before its context became a global
([7.1](#71-version-1-spend-what-is-proven-and-say-it), item 7). It is how a compiler, an editor, a scene graph or an entity
system is written, and it is how a model writes one. Nothing in the
ladder of section 3 reaches it. A `requires n < ctx.nodes.len` moves the
check to a caller that read `n` out of a field; an `ensures` on the
function that made the node is forgotten the moment the id is stored. The
tool for a stored id is an index type, and an index type cannot name
`ctx.nodes`, because `ctx` is a parameter. So the largest class of
remaining checks waits on one of two things: the program keeping its
context as a global root, which works today and which nothing tells its
author, or a type that can name an array through something other than a
global ([section 7](#7-order), versions 1 and 3).

**What the checks cost.** With every abort in the benchmarks declared
unreachable, the median benchmark changes by 0% under MSVC and gets 2%
slower under clang, and the rows that move more move in opposite
directions under the two compilers ([4.2](#42-abort-free-loops)). The
checks that remain are not where the time is. The exception found since is
the shape above: with an id read from memory at every step,
`goose_in_goose` spent 12% of its time on its index checks.

**Where time is.** In a loop the C compiler leaves scalar for want of an
aliasing fact Goose holds: 1.8 to 1.9 times on a stencil under MSVC,
inferred with no annotation by a prototype
([4.1](#41-distinct-roots-as-restrict)). In a call or a load the C
compiler cannot move: 58 times on a constructed case under clang, from
`restrict` on one parameter, where a `pure` attribute does nothing
([3.4](#34-effects-pure-and-frames)). And in a base and a length read
again in every iteration, in 44% of the loops that index through a
reference or a field ([4.2](#42-abort-free-loops)).

**What the claims would say today.** Of the functions in the programs
with real work, 28% may not abort at all through everything they call,
and 37% keep no bounds check, with nothing written; 2 of the 760 declare
it ([3.3](#33-abortfree-no-runtime-check-of-any-kind)). An `assert` at
the head of a function, read as a `requires`, is established by two of
every three calls as the callers stand, and in the sample that was read
closely the calls that fail got their array from a call
([3.2](#32-contracts-in-the-fact-language-requires-and-ensures)). Three
loops in four are a `for`, and one function in six is in a recursive
cycle ([3.5](#35-termination)).

**What did not pay.** Naming an array reached through an inlined callee's
reference parameter as the caller names it, so that the callee's
`c.nodes.len - 1` is the caller's, was prototyped because a three-line
example needs it. Over the corpus it discharges 24 of 5,996 kept sites.
It was not on the plan for that; it is built all the same, because without
it a call established a `requires` when it stayed a call and not when it was
inlined.

**What the numbers change.** Three things, which sections 0 and 7 follow.
Speed that a proof can still buy is in what the C compiler is not told,
not in what the program still checks, so the two items of 4.1 lead and
the ladder is argued on its claims alone. The reach of the ladder over
the checks that remain is bounded by a class that needs types, so that
class gets a track of its own. And the claims are mostly true already and
unsaid, so the report that says them comes before any new word.

## 3. Correctness: a ladder of claims

### 3.1 Principles

1. **One prover.** Every claim is discharged by the difference-constraint
   pass, extended where this note says so, or by the checker's existing
   analyses (effects, roots, flow). No second engine. What the prover
   cannot show is a compile error in a claiming function and a runtime
   check elsewhere, exactly as `checkfree` already divides the world.
2. **The spec fixes a core.** As for `checkfree`, the spec lists what
   every implementation must prove for each claim, so a program written
   to the core compiles under every version of the pass. Beyond the core
   is implementation-defined, and a claim that stops compiling because a
   caller elsewhere changed is reported at that caller.
3. **Claims are read in the signature.** Preconditions, postconditions,
   effects and the abort-freedom of a function are written between its
   signature and its body, because that is what a reviewer reads first.
   `assert` stays a statement, since it is a fact about a point in the
   body.
4. **A claim changes nothing about what the program computes.** Like
   `checkfree`, `simd` and `inline`, the claims are checked and then
   erased; a program with its claims removed means the same thing. The one
   exception is `requires`, which is an `assert` and behaves as one: it
   is a check at the function's entry wherever the compiler has not shown
   that every call establishes it. No other claim ever puts a check into
   a program.
5. **Gradual.** Nothing is required anywhere. A program with no claims
   compiles as today, and a function gains claims one at a time, in the
   order they pay.

### 3.2 Contracts in the fact language: `requires` and `ensures`

**Status: both are built.** As built, `requires` differs from what follows
in four ways:

* *Conjuncts are judged one at a time*, so a call that establishes one and
  not the other leaves one check.
* *A check inside a recursive cycle can go too.* A call in the cycle is
  judged with the clause as a fact of the body that makes it, which is an
  induction over the calls: the first call to break the clause would need a
  body that was entered with it broken.
* *A call that can only fail is a compile error.* Each specialization is
  judged separately, with its own generic arguments. The analysis can
  infer what a simple integer helper returns even without an `ensures`
  clause (spec §9.3).
* *The clause has a restricted syntax* (no integer field or element reads,
  no `||`). Accepted arithmetic can still be beyond the prover. For example,
  two evaluations of a remainder can leave two checks (spec §7.17).

And `ensures` in these:

* *Every result can have a name*, not one alone: `-> lo: i64, hi: i64
  ensures lo <= hi`.
* *The proof is of the code as written*, ahead of the optimizer, in the walk
  that finds what can only fail. So whether a function compiles does not
  depend on the optimization level, and code that never runs is held to its
  clause too.
* *A clause names only what the caller can tell.* Beside a `var` parameter,
  that leaves out a field of a result or of a parameter passed by value and
  the length of an array passed by value. The function may have changed its
  own copy.
* *Some integer results can be inferred without a clause.* For instance,
  the compiler can follow the choices in `min`, `max`, `clamp` and `abs`,
  which the fact language could only express in part for want of `||`.

The check sits in the callee or nowhere; the third and fourth placements
below are not built.

**What they are.** A `requires` clause is a proposition in the prover's
language that every call must establish; an `ensures` clause is one that
every return must. The language of propositions is deliberately the
domain's: comparisons (`<`, `<=`, `==`, `!=`, `>=`, `>`) between terms
the pass can read (integer parameters and results, `.len` of parameters
and of globals, constants, sums and differences with constants, the
products and quotients the pass already handles), joined by `&&`. An
index-type parameter already carries its proposition in its type, and a
`distinct` parameter its own
([4.3](#43-par-for-shared-memory-iteration-proven-race-free)); `requires`
is for relations between things.

```goose
var nodes: Node[>..] = [];
type NodeId = u32 in nodes;

// Today: the assert is a fact for the body and a check inside every call.
checkfree fn sum_at(ids: NodeId[:], weights: i32[>..]&) -> i64 {
    assert(weights.len >= nodes.len);
    var t = 0;
    for id in ids { t += nodes[id] + weights[id]; }
    return t;
}

// Proposed: the same fact, stated in the signature and judged at each call.
checkfree fn sum_at(ids: NodeId[:], weights: i32[>..]&) -> i64
    requires weights.len >= nodes.len
{
    var t = 0;
    for id in ids { t += nodes[id] + weights[id]; }
    return t;
}
```

**`requires` is an entry `assert` that every call is judged against.**
The clause is the function's first statement, an `assert` in every
sense: the body has it as a fact from its first statement on, however the
function was reached, and it is a check wherever it is not proven away.
The word adds three things to an `assert` written there.

1. *It is judged at each call.* At a call that stays a call, the pass
   reads the clause in the caller's state with the parameters standing for
   the arguments: an integer parameter is the argument's term as it was
   sampled, a parameter's `.len` is the length of the array passed, a
   global is itself. A call that establishes the clause owes no check; a
   call that does not runs the check once, before the callee's body. Where
   the code of that check sits is the compiler's choice (below). A copy
   inlined into a caller is judged there by itself, as any `assert` is.
2. *A claiming caller must establish it.* Inside a `checkfree` or
   `abortfree` function, a call that does not establish a callee's
   `requires` is an error at the call that names both ("the call at line
   40 does not establish `weights.len >= nodes.len`"): the diagnostic
   [index_types.md §6.5](index_types.md#65-diagnostics) wanted and could
   not give, since the fact had no name to report.
3. *It is in the signature*, which is where the reviewer, the report and
   the editor's hover read it.

A function the pass cannot see every caller of keeps its check: a thread
entry, an `export fn`, a `format` overload, one inside a recursive cycle
(whose calls are judged after it). The fact holds there all the same, and
for a cycle that is new: its functions get entry facts today from nowhere.

**Where the check sits is the compiler's choice.** The meaning fixes only
that a call which does not establish the clause runs its check once, before
the body, and that a call which does establish it need not. Neither the
program nor the report can tell where the compare was compiled, so the
compiler places it per specialization, from what the call sites recorded:

* *Every call establishes it:* no check anywhere.
* *In the callee*, as an `assert` is today: one copy, and every call pays
  the compare, the ones that proved it included. Right where few calls
  prove it, and the only choice for a function whose callers the pass
  cannot all see (above).
* *At the calls that do not establish it*, the callee compiled without:
  the calls that prove it pay nothing, and the check is in the caller's
  flow, where a call in a loop with invariant arguments has its check
  hoisted out of the loop as any invariant test is. That is the case with
  a speedup in it: one compare per call becomes one per loop. It costs the
  clause instantiated over the argument temporaries at each such call.
* *Both*, where the function is large and its calls split: a checked entry
  that runs the checks and continues into the body, which the establishing
  calls enter directly.

The choice is a cost decision like inlining's: the count of calls that do
and do not establish the clause, whether an unproven call sits in a loop,
and the size of the check. A check that fails reports the same either way,
the clause and the call. [2.4](#24-what-is-left-at-run-time-measured) puts
the cost of every remaining check together at nothing measurable, and a
callee small and hot enough for one compare to matter is inlined, where
the clause is judged site by site already; so the first implementation
takes the first two placements, and the third and fourth come when the
report shows a function whose calls split and whose check is in a hot
loop. Nothing a program says changes when they do.

*Measured.* The probe read every callee's leading `assert`s as a clause
would be read, at each call that stays one. In the programs of the
repository, 14 of 21 such calls establish the clause, and 73 of 89 calls
of the standard library's (with Goose's inliner off, to have more calls:
20 of 35, and 113 of 164). The calls that fail in
`samples/22_image_filters.goose` are of one kind, and it is the next
clause's subject: `main` fills its image through `generate(img)`, a call,
and then knows nothing of `img.len` when it calls `blur(img, tmp)`, whose
first line is `assert(src.len == W * H && dst.len == W * H)`.

**`ensures` is proven at every return, and never checked.** The clause
names the results by the names the signature gives them (`-> at: i64`;
[section 8](#8-open-questions)), the parameters, and lengths as they are
when the function returns.

```goose
// The result is an index of xs, so xs[clamp(i, xs)] needs no check anywhere.
fn clamp(i: i64, xs: i64[:]) -> at: i64
    requires xs.len > 0
    ensures 0 <= at && at < xs.len
{
    if i < 0 { 0 } else if i >= xs.len { xs.len - 1 } else { i }
}

// A header parser: what is left of the input starts at the result.
fn skip_header(b: u8[:]) -> start: i64
    ensures start <= b.len
{ ... }

fn body(b: u8[:]) -> u8[:] { b[skip_header(b)..] }    // no slice check

// The sample's generator, and what main lacks today.
fn generate(img: u8[>..]&)
    ensures img.len == W * H
{ ... }
```

* *At the return.* Every `return` must establish the clause, by the pass,
  from the body and the function's own `requires`. One that does not is a
  compile error naming the return and the clause. No check is ever emitted
  for an `ensures`: a function that cannot prove what it promises writes
  `assert(at < xs.len)` before the return, and that `assert` is then the
  check, in the source, where a reviewer sees it. The October text made an
  unproven return a silent check; that is a cost at an exit that nobody
  wrote, which principle 4 below rules out, and the model's repair is the
  same one line either way.
* *Modularly.* The proof may use the `requires` and nothing else about the
  callers, so that no call elsewhere can make an `ensures` stop compiling
  (principle 2). In the pass that is one more judging walk for the
  specializations that have a clause, entered with the clause's own
  `requires` instead of what the call sites established. What that walk
  proves it may also mark, since the ordinary walk knows at least as much.
* *At the call.* The caller gets the clause as facts after the call's
  kills: about the result, which today is a value with no base, and about
  the lengths the clause names, at their generation *after* the call. That
  second part is what a summary cannot give: a call of `generate(img)`
  kills every fact about `img.len`, because the summary says `generate`
  resizes it, and `ensures img.len == W * H` states it again.
* *What the first version says.* One integer result, or the length of one
  array or slice result; lengths of parameters at exit; integer parameters
  that the body does not reassign, so that the name means one value.

*Measured.* The upper bound for result facts is the share of kept index
checks whose index is a local initialized from a call, 12% in programs,
or a call itself, 1%. The upper bound for everything a call could say
about lengths, exit lengths and better summaries together
([4.2](#42-abort-free-loops)), is what the probe proves when calls kill no
length at all: 13% of the kept index checks and 17% of the kept slice
checks. Both are bounds; the real figures need the clauses written.

*Measured since.* The real figure is far below the bound. With clauses on
30 functions of the standard library and on `generate`, the programs in
`bench/` and `samples/` and the Goose compiler in Goose lose 55 index checks,
3 slice checks and 8 others, of 12,658, 1,756 and 1,144. That is 2% of the
index checks that were kept, and 14 of the 55 and all 8 others come from what
the analysis learned on the way (counters and pushes after a loop, `min` and
`max`). Most calls that return an index are inlined, and then the caller had
the fact before. The
gain is where they are not: recursive cycles, larger functions such as `json`'s
scanners and `path::split`, and every call at `-O0`. What the clauses do for
a reader and for an error message does not show in such a count.

**The boolean guard is deferred.** The usual Goose shape for "found or
not" is a second `bool` result, so the fact that matters is conditional:

```goose
fn find_slot(keys: u64[:], k: u64) -> idx: i64, found: bool
    ensures found: 0 <= idx && idx < keys.len       // where found holds, idx indexes keys
{ ... }
```

`found: P` would be stored as a fact that waits on a boolean and joins the
state where that boolean is known true (`if found`, `guard found else`,
`assert(found)`). It is the one addition the domain would need for the
idiom, and nothing in the measurements sizes it, so it waits for
experience with unconditional clauses. Until then such a function returns
a `T?` or an enum, which narrow by the rules that exist.

**What the clauses cannot say** is anything about contents, anything
quantified, anything about values the domain does not track (a `u64`
local, a float). This is a feature: the clauses stay the size of a line,
and a reviewer who knows the prover's vocabulary knows what each one
means. A function whose correctness needs more is a function whose
correctness is established by tests, as today, and
[3.7](#37-what-stays-out) says why the line is drawn here.

**Interaction with the rest of the language.**

* *Inlining.* An inlined callee's `requires` is its leading `assert`,
  judged in the caller's flow; its `ensures` is granted at the inlined
  body's exit, so inlining does not change what is proven.
* *Function values and dispatch.* A call that may reach several functions
  is a call of each: each `requires` is judged, and the caller gets the
  meet of the `ensures`.
* *Recursion.* A cycle's functions keep their `requires` checks and get
  them as entry facts in every round; their `ensures` are granted to back
  edges as they are to any call.
* *Generics and overloading.* A clause is checked with each
  specialization's body, and takes no part in resolution.
* *`return … from`.* A long-distance return lands at the target's
  destination, written by code that cannot judge the target's clause. The
  first version refuses an `ensures` on a function such a return targets.
* *`defer`.* A deferred body runs after the returned value is built; an
  `ensures` about a length a `defer` may change is judged after its kills,
  which the pass applies at every exit already.
* *`export fn`, thread entries.* A `requires` is their entry check, as an
  `assert` there is now.
* *`extern fn`, `coro fn`.* No clauses in the first version: an extern has
  no body to hold a check or to prove a promise, and an `ensures` on one
  would be an assumption, which this note does not have
  ([3.7](#37-what-stays-out)).
* *Index types.* A `requires b.len >= a.len` is the standard companion of
  an `a`-indexed parameter used on `b`, and the `checkfree` core gains a
  clause: "an index of `a`'s index type into `b`, where `b.len >= a.len`
  is a `requires` of the function".

**Cost.** Calibrated against what has landed with the same footprint
(parser, checker, dump, formatter, hover, grammar, fixtures): a `distinct`
parameter was +202 lines in 24 files, `extern pure fn` +104 in 12, index
types +685 in 19.

| Piece | Where | Size |
|---|---|---|
| a condition the facts prove, and an `assert` that loses its check to it (the primitive both clauses stand on; [section 7](#7-order), version 1) | `bce.h` beside `CondFacts`, one flag in codegen | 55 lines in the probe |
| `requires`: the clause after the signature, kept as the body's leading `assert` in every specialization | parser, as `coro fn`'s `yield T resume U` is parsed; dump, formatter, hover, grammar | about 150 |
| reading a clause at a call: parameters stand for the arguments | `TermOf` and the length terms, under a substitution; the memo of derived terms bypassed | 45 lines in the probe |
| placing the check: none when every call proves it, in the callee otherwise; the error in a claiming caller | beside `Sites` and `KeptInCheckfree` | about 100 |
| later, where measured: the check at the calls that do not prove it, or a checked entry beside the body | codegen: the clause over the argument temporaries; a second entry | about 150 |
| `ensures`: named results in a signature | parser, dump, formatter, hover, grammar; the larger part | about 200 |
| the clause typed with the results in scope; the modular walk; each `return` judged | checker, `RunSpec`, `Return::BceWalk` | about 200 |
| facts at the call: the result's base, lengths after the kills | `Call::BceWalk` | about 100 |

That is about 350 lines for `requires` and about 500 for `ensures`,
before fixtures and spec text: the size of index types and a quarter, as
estimated in October, but cut so that `requires` lands alone and first.
The runtime cost is at most what the `assert` costs today, one comparison
per call, and nil at a call that proves the clause once the check is
placed at the calls.

**Gain.** Not speed: an `assert` outside a loop costs nothing that can be
measured. For the reviewer, the precondition is in the signature and the
compiler says at which calls it holds. For the prover, results get facts,
lengths get facts that survive a call, and recursive cycles get entry
facts. For the model, the error at a call that does not establish a clause
names the clause and the site, which is the kind of message that closes a
loop in one iteration.

### 3.3 `abortfree`: no runtime check of any kind

*Built, December 2026* ([7.2](#72-version-2-claims-in-the-signature), item
10). What follows is the design before that.

**What it is.** `abortfree fn` is `checkfree` extended to every abort of
spec §9.3 that a proof can remove. The table has, for each kind, what the
probe of [2.4](#24-what-is-left-at-run-time-measured) counted in the
repository's programs: source sites, and the share the pass's facts
discharge at the site as it stands, in every specialization and inlined
copy of it.

| Abort | Proof obligation | Sites | Discharged | Status of the proof |
|---|---|---:|---:|---|
| index out of bounds | as `checkfree` | 8,566 | 64% | exists, and removes the check |
| slice out of bounds | as `checkfree` | 2,165 | 63% | exists |
| conversion into an index type | as `checkfree` | 80 | 63% | exists |
| `pop` on empty | `len >= 1` | 387 | 74% | exists (`Call::nobc`) |
| `pop_n`, `resize` out of range | `0 <= n <= len`; `n >= 0`, and `n <= cap` for a limited array | 291 | 76% | the facts suffice as often as shown, and nothing uses them: both checks are always emitted |
| limited-array capacity overflow | `len < cap` at a `push`, `len + k <= cap` at an `append` | 183 | 21% | the domain has `Place::cap`; judging the operation is new and small |
| division or `%` by zero, `i64.min / -1` | divisor `!= 0` | 877 | 81% | 49% are computed unsigned by proof (`Binary::nonneg`), 28% have a constant divisor, and at 4% the facts put the divisor at 1 or more without the left operand being known non-negative, which nothing uses yet |
| `assert(c)` | `c` proven at that point | 937 | 7% | new: the dual of `CondFacts`. Most of the rest are tests' assertions about values, which no fact covers |
| `abort(msg)` | unreachable | 365 | none judged | new: an error unless the path is dead, which the pass knows for a branch whose condition it refutes |
| the pools' and builtins' own checks (`free_slice`, a slice pool's length, `chunk`, `resume`, a queue's limit) | each its own | 358 | none judged | per builtin; most are a length or an index the domain can state |
| relative-reference offset overflow at store | the root's span fits the width | not counted | | decided by the C preprocessor today, from the stack reservation: a program built with a 2 GB reservation has none for `u32` links |
| data-stack and native-stack exhaustion | none | | | excluded by definition, as native-stack exhaustion is excluded from everything today |
| debug-only overflow and conversion checks | none in release | | | excluded: the claim is about release semantics. A separate `nowrap` rung could later ask the prover to show no signed wrap, using its `NoWrap` reasoning |

As `checkfree` does since November 2026, the claim holds what the function
calls to the same rule without their saying so: a callee is judged where
it runs inside a claiming function, and the error names the chain of
calls. An `extern fn` is trusted, as its types are. `print` and `str` are
builtins that cannot fail short of stack exhaustion, and `format` into a
limited array is a capacity check like any push. `qput` cannot abort;
`qget` blocks and is excluded from `abortfree` as a matter of taste rather
than proof (a function that can block forever is not one a reviewer wants
under this word). The guarantee: *while an `abortfree` function executes,
the only way the program can end is `exit`, a stack guard, or a contained
worker's parent being killed.*

```goose
let W = 2048;

abortfree fn blur(src: u8[>..]&, dst: u8[>..]&)
    requires src.len == W * W && dst.len == W * W
{
    for y in 1..W - 1 {
        for x in 1..W - 1 {
            let i = y * W + x;
            let s = src[i - W - 1] + src[i - W] as u16 * 2 + src[i - W + 1]
                  + src[i - 1] as u16 * 2 + src[i] as u16 * 4 + src[i + 1] as u16 * 2
                  + src[i + W - 1] + src[i + W] as u16 * 2 + src[i + W + 1];
            dst[i] = (s >> 4) as! u8;                  // >> 4: no division, no check
        }
    }
}
```

The only change from today's `checkfree` version in `bench/goose/blur.goose`
is that the length facts, which that version gets from its call sites,
are now the function's own contract, so a new caller that passes a wrong
size is reported at the call rather than making `blur` stop compiling.

**The abort set as an inferred effect.** The judgement behind the claim
is useful without the claim. A *may-abort set* (bounds, division,
capacity, `assert`, `abort`) per specialization, from the checks that
survived and the callees' sets, over the same call graph the effect
summary uses: `abortfree` is the claim that the set is empty, the report
([3.6](#36-the-certificate)) prints the set for every function whether or
not it claims anything, and a caller sees what a callee may still abort
on. Zig's error sets are the model for inferring and subtyping such a
set, minus Zig's blind spot that its panics are not in it
([3.8](#38-prior-art)). The probe computed these sets, and they say how
far the code that exists is from the claim:

| Functions, all specializations merged | Programs with real work (benchmarks, samples, `goose_in_goose`) | Standard library |
|---|---:|---:|
| counted | 760 | 299 |
| keep no check of their own | 40% | 54% |
| may not abort at all, through everything they call | 28% | 36% |
| keep no bounds check through everything they call, so `checkfree` would hold as written | 37% | 44% |
| of those, may still abort some other way | 67 of 281 | 24 of 131 |
| declared `checkfree` | 2 | 0 |

Three readings. A quarter to a third of all functions meet the strongest
claim today with nothing written, and nobody knows which, because nothing
prints it. The two rungs are not one: a quarter of the functions that are
free of bounds checks abort some other way (in the programs: division 21,
capacity 21, `assert` 16, `abort` 15, `resize` 6), so folding `checkfree`
into the stronger word, which [section 8](#8-open-questions) asked about,
would cost a quarter of its present reach. And the claims are barely used:
2 of 760. A report that says "this function would hold `abortfree`" is
what turns an inferred property into a pinned one.

**Why this rung matters.** A reviewer of generated code wants exactly this
sentence: "nothing in here can fail". It is SPARK's Silver level, absence
of run-time errors, which Altran makes its default level at every safety
integrity level and which Thales reached in half a day to a day on its
case studies; and SPARK's own history says that at this level nearly every
annotation can be inferred ([3.8](#38-prior-art)). Its part in the speed
features is smaller than the October text had it. `par for` does not need
it ([4.3](#43-par-for-shared-memory-iteration-proven-race-free)), and a
kept check costs a C compiler nothing that can be measured outside a loop
it would otherwise vectorize ([4.2](#42-abort-free-loops)). What still
needs a body that cannot abort is a lane lowering with masks and a GPU
kernel ([4.4](#44-explicit-simd), [4.5](#45-the-same-bodies-on-a-gpu)),
and a call the C compiler is to move: a helper with one kept check is, to
clang, a function that may print and exit, and it will not hoist it
([3.4](#34-effects-pure-and-frames)).

**Cost.** The judgements are small and the probe has the five that matter
(capacity, `pop_n`, `resize`, a divisor, `assert`), each a query or two
where the operation is walked. Making them remove their checks is a flag
per operation that codegen honours, as `Call::nobc` is for `pop`; that
part is version 1 and needs no word. The claim itself is `checkfree`'s
machinery over a wider set: `VerifiedSpecs` already finds what runs inside
a claiming function, and `KeptInCheckfree` already records each kept check
once with its reason and its chain of calls, for three kinds. The spec
gains a core list per abort kind, like §7.14's. The library cost is real:
36% of the standard library is there already, and the helpers a claiming
program reaches (`min`, `max`, `swap`, the `vec` operations, `sort`'s
partition) have to follow, which is a pass over the library that also
audits it.

**False rejections.** Code that is correct but not provable in the domain
is rejected and must be restructured or given a `requires`. The known
shapes (implementation.md §9.1's "kept" list) are indices loaded from
storage without an index type, `u64` counters, loop exits that are
disjunctions, and doubling counters. The `checkfree` corpus in the
repository already lives inside these limits; `abortfree` adds divisors,
which are usually constants or lengths already known positive, and
`assert`s, which move to `requires`.

### 3.4 Effects: `pure` and frames

**What exists.** Everything a declared effect would be checked against is
inferred already, in three places:

* The bounds-check pass summarizes every specialization (`ComputeEffects`,
  implementation.md §5.8): the storage it may resize or overwrite, by
  parameter, global or captured local, and the integers it may write. A
  call kills what the summary names.
* The checker on the `rfc-par-for` branch keeps a second summary per
  specialization (`FnSpec::effects`, `FnSpec::outerwrites`): whether the
  body or a callee prints, uses a queue or a thread, exits, calls an
  extern not declared `pure` or needs a data stack, and which variables
  outside its own activation it writes. A marked loop's body is admitted
  by it ([4.3](#43-par-for-shared-memory-iteration-proven-race-free)).
* The writability inference knows, per reference parameter, whether the
  body writes through it.

The same branch has `extern pure fn`, the declarer's assertion about a C
function, and makes `pure` before a function with a body an error, on the
ground that a Goose function's effects are inferred. The only set no pass
records is the mutable globals a body *reads*.

**`pure fn` as a claim.** The function is a function of its arguments: it
writes nothing outside its own locals and its result (no global, no
pointee of a reference parameter, no element of a slice parameter), reads
no mutable global (`let` and `const` globals are values and may be read),
calls only functions that are the same and `extern pure fn`s, and does not
`print`, use a queue, spawn, or `return … from`. This is D's definition
less its "weak purity" (D lets a `pure` function mutate through its
parameters, [d-pure]). The known friction, in D and Nim alike, is debug
output: both ended up with a special `debug` print that purity ignores
([d-pure], [nim-effects]). Goose should not; a `print` in a `pure`
function is a rejection, and the model removes it.

The branch's refusal of the word is right about where the facts come from
and leaves out what a claim is for. An inferred effect is a report: an
edit that adds a global write to a helper changes a line in a tool's
output, somewhere. A claimed one is a pin: the same edit is an error at
the function that said `pure`, in the next compile. That is the step
`checkfree` took from "the pass removed the checks" to "this function says
it has none", and SPARK's practice with `Global` is the same: GNATprove
"generates precise data and flow dependencies" itself, the user prints
them with `--flow-show-gg`, and a written aspect is a pin against change
rather than a proof ([spark-gg]). So the order is inference, then the
report, then the pin. Version 1 prints the inferred effects per function
([3.6](#36-the-certificate)) and adds no word. Version 2 accepts `pure fn`
on a body as a pin of the summary, which lifts that one error.

**Frames.** `reads(symbols)` and `writes(dst, counts)` would list the
globals and parameters a function may read, and may write through or
resize, with the inferred summary checked to be a subset. Goose is in the
position Prusti is in for Rust, where ownership *is* the frame and no
frame annotation is ever needed ([prusti]); Dafny, by contrast, needs
`reads` and `modifies` on everything and gave methods `reads` clauses only
in 2023 ([dafny-reads]). The report shows a function's frame without
syntax, and nothing measured asks for more than that, so frames as clauses
are not on the plan.

**What the compiler spends: not the C attribute.** The October version of
this section proposed emitting `__attribute__((pure))` and `((const))`.
Measured, that buys nothing: a C compiler that is handed the whole program
as one translation unit infers both for itself, and what stops it moving a
call is aliasing. The test is a kernel that adds a helper's result to
every element, `out[i] = src[i] + weigh(table, k)`, where `weigh` is a
loop over `table` that stays a call (Goose's inliner off, and `noinline`
in the C so that the C compiler's does not undo that). The generated C,
edited by hand, best of seven runs:

| The generated C | clang | MSVC |
|---|---:|---:|
| as generated | 1,569 ms | 1,703 ms |
| `__attribute__((pure))` on `weigh` (`__declspec(noalias)` under MSVC) | 1,607 | 1,700 |
| `__restrict` on the data pointer of `out` | 27 | 1,859 |
| both | 26 | 1,552 |

Without being told, clang knows `weigh` only reads, and it hoists the call
out of the loop the moment it knows the stores through `out` cannot reach
`table`: 58 times faster, from a qualifier on another parameter. The
attribute changes nothing in either column, and MSVC does neither. (Left
free to inline `weigh`, clang hoists nothing in any of the four forms,
1,439 to 1,671 ms: a loop spliced into another is no longer a call it can
move.) So the
effect summary's worth to the C compiler is what it says about *aliasing*,
which is [4.1](#41-distinct-roots-as-restrict), and a function's own
purity is worth declaring to C only where C cannot see the body: the
runtime already declares libm's functions `const` for that reason, and
`extern pure fn` should carry `__attribute__((pure))` on its prototype,
which the branch does not emit yet.

Later, `pure` is the precondition for evaluating a call at compile time:
Goose has an in-process backend, so a `pure` call on constant arguments in
a `const` initializer or a `const for` count could be run by the compiler
and replaced by its result. That is a feature of its own and only noted
here; it is the use that would make the pin worth more than the report.

**Cost.** Version 1 is the attribute on extern prototypes, about ten
lines, and the effects in the report. `pure fn` in version 2 is the size
of `extern pure fn` (+104 lines in 12 files on the branch) and a half
more: the word is parsed already; the check runs where a specialization's
body is finished, over the summary (no effect bit but the data stack's, no
outer write, no written parameter), plus a set of mutable globals read,
recorded where `outerwrites` is; and the diagnostic has to name the
statement, so each effect keeps its first site. A function value passed
to a `pure` function is judged per instantiation, which is how the summary
already works.

### 3.5 Termination

**What is cheap.** A `for` over a range or a count terminates; a `for`
over an array terminates when the body does not grow the iterated array,
which `ForLoop::fixedlen` already decides (growth during iteration is
legal, implementation.md §3.15, and a loop that pushes onto what it walks
can run forever). A `while` loop terminates when the recording walk has found a
monotone counter that the condition bounds (`while i < n { …; i++; }`,
`while d > 0 { d--; …; }`, the heap sift-up whose index only moves down),
which it already finds for the bounds facts. `loop` and a `while` whose
condition the walk cannot relate to a monotone variable need a variant:
`decreases e` (placeholder), an integer term the prover must show
decreases on every path through the body and stays non-negative, which is
the same recording-walk machinery applied to a programmer-named term.
Recursion over an integer argument needs the same: `recursive fn f(n: i64)
decreases n`, with every recursive call's argument shown smaller and the
base case shown to be `n >= 0`-guarded.

**What is not.** Recursion over a structure linked through a pool
(`Node&<u32 in nodes>`) is not well-founded in anything the prover can
see: the links may form a cycle, and acyclicity is a content invariant.
Such a function can claim termination only with a fuel parameter
(`decreases depth`), which is a real change to the code and sometimes to
the algorithm. Walks that mark visited nodes terminate because the set of
unmarked nodes shrinks, which is again a content fact. This is an honest
limit of the one-prover principle; SPARK and Dafny have the same limit
for heap-linked structures and ask for a ghost measure.

**How much is automatic.** The C studies give the baseline for a
language whose loops are written with `for (;;)` and `while`: about a
quarter of loops are syntactically bounded (44% in WCET code), about a
third are counted `for` loops, and an abstract interpreter that
recognizes monotone counters and `A < B` conditions bounds 75% of 4,090
cBench loops and 93% of the Mälardalen WCET suite ([loop-patterns],
[loopus]). Goose starts far above that baseline because its `for` is
counted or ranges over an array by construction, which is SPARK's
situation too: "for-loops always terminate in Ada", so variants are
asked only of `while` and plain loops ([spark-variants]). Dafny guesses
`B - A` for a `while A < B` ([dafny-termination]), Lean infers measures
of the same shape and prints the one it found ([lean-termination]), and
Liquid Haskell's default metric alone proves 65.7% of recursive
functions terminating, the rest costing 1.7 annotation lines per hundred
([liquid-termination]); the certificate should print Goose's guess the
same way, so a reviewer reads the variant rather than trusting that one
exists. Every mature
system also has a loud escape hatch (`decreases *`, `partial`), and the
residue that needs one is the same everywhere: search loops, parsers,
fixpoints, `loop { … break }` state machines.

**What this repository's loops look like.** The probe of
[2.4](#24-what-is-left-at-run-time-measured) classified every loop it
walked, by source site:

| | loops | `for` over a sequence | `for` over a range or count | `while` on a counter the pass knows is monotone | other `while` | `loop` |
|---|---:|---:|---:|---:|---:|---:|
| programs (tests, benchmarks, samples) | 4,302 | 31% | 44% | 7% | 10% | 9% |
| standard library | 231 | 16% | 26% | 26% | 18% | 14% |

So the classification that costs nothing covers about four loops in five
in programs and two in three in the library, before asking whether a `for`
grows what it walks. The residue is what every system above reports:
`loop { … break }`, and `while` loops on a queue's length, a parser's
cursor or a flag. And 509 of the 3,074 functions in those programs, 17%,
sit in a recursive cycle, each of which would need a variant.

**What it buys.** For the reviewer, "`terminating`" on a parser or a
solver is a real claim. For the optimizer the gain was to come through the
combination: a function that is `pure`, `abortfree` and terminating is a
value of its arguments and nothing else, which is what C's `const`
attribute asserts. [3.4](#34-effects-pure-and-frames) measured what that
attribute is worth where the C compiler sees the body, which is nothing.
Termination is therefore a claim for the reviewer alone, and the plan
gives it one thing in version 1: the report prints the class of every loop
and whether a function is in a cycle, so that "every loop here is counted"
is something a reviewer can read off. A `terminating` word and
`decreases` come when a program asks for the claim.

**Cost.** The counted-loop and monotone-`while` cases are a classification
of what the recording walk already finds, so they are cheap. Variants are
a modest addition. The rule for recursion rides on §7.8's existing
cycle machinery. The spec text is the larger part. This rung comes after
the others because its gain per line is lower.

**Two more claims, considered and deferred.** A *data-stack bound*
(`datastack(N)`, placeholder) is unusually tractable in Goose: call
targets are static and recursion is restricted, which is exactly where
the commercial stack analyzers lose precision (GNATstack is
"conservative" about recursion, `cargo-call-stack` breaks on indirect
calls, [gnatstack], [cargo-call-stack]), and a function's frame on each
data stack is a sum of sizes the prover can often bound. But sizes are
usually data-dependent, so the claim would be rejected for most code and
should wait for an entry point that needs a budget; the native C stack
cannot be claimed in the language at all. *Constant time* is not a claim
a language that emits C can make: Jasmin and FaCT get it from a
secret/public type system plus a backend they control, and Rust's
`subtle` and Zig's `timingSafeEql` are documented as best effort against
the optimizer ([jasmin-ct], [subtle]). A *no floating point* claim
(Ada's `No_Floating_Point`, [ada-restrictions]) is trivial to check and
occasionally wanted for determinism across C compilers; it is a one-bit
flag in the summary if anyone asks.

### 3.6 The certificate

A report, per function, of what the compiler established about it and
what it did not. The pass records why every kept check was kept
(`KeptWhy`), for the errors of `checkfree`; the report prints the same for
every function, claimed or not, with the abort set and the effects beside
it:

```
blur  bench/goose/blur.goose:18  checkfree
  checks       10 index: all proven
  may abort    nothing                                  would hold: abortfree
  effects      writes dst (elements); reads src; no I/O, no globals
  loops        for y (19): counted; for x (20): counted, independent (asserted to the C compiler)
bfs  bench/goose/graph.goose:27  checkfree
  checks       9 index, 3 conversions to Vertex: all proven
  may abort    assert at 28 (pool.len >= dist.len): not established by the call at 75
  effects      writes dist (elements), q (resized); reads pool; no I/O
  loops        while (34): monotone counter; loop (40): no bound found
check_expression  test/goose_in_goose/checker.goose:247  recursive
  checks       index: some proven, most kept, among them
    258  ctx.symbols[s]     s is the result of lookup(...): an ensures on lookup would carry it
    263  ctx.types[v.ty]    v.ty is read out of a field: an index type for Value.ty would
                            carry it, which needs ctx.types to be a field of a global root
  may abort    index, and through what it calls: index, abort
  effects      writes ctx.nodes (elements); no I/O
```

The shape and the wording are a sketch; the content is not. The probe that
produced
[2.4](#24-what-is-left-at-run-time-measured) is this report with its
printer missing: every line above is a record it already writes, per
check and per function. What the first version prints:

* **Per function**, all specializations merged: the claims it declares;
  its abort set, its own and through what it calls, by kind; each kept
  check with its line, the reason in the terms `checkfree`'s error uses,
  and the remedy where there is a standard one; the calls at which a
  callee's `requires` is not established; its effects (I/O, queues,
  threads, externs, outer variables written, and per parameter whether it
  is read, written, resized, or only grown); each loop's class, whether it
  got the independence assertion of
  [4.1](#41-distinct-roots-as-restrict) and whether it reads a view again
  in every iteration; and the strongest claims it would hold as written.
* **Per program**, the totals of 2.4's tables.
* **Against an earlier report**, what an edit lost: `--claims-since`
  ([7.2](#72-version-2-claims-in-the-signature)).
* **Three forms**: text from `goose check --claims`; the same as JSON, for
  tools and for the model that is iterating; and a code lens over each
  function ("no aborts · no effects", "5 checks kept"), which costs the
  language server nothing new, since it runs the pass already to report
  `checkfree` errors.

The "would hold" line is how a claim gets written. Of the 760 functions
in the programs with real work, 214 may not abort and 2 say so
([3.3](#33-abortfree-no-runtime-check-of-any-kind)): the property is
there, and nobody is told. A model that reads "would hold: abortfree"
adds the word, and from then on the next edit that breaks it is an error.

The October text had a second half: recording, for every check that was
*removed*, the fact that removed it and the statement the fact came from.
It is deferred. The pass answers a query with a shortest path over facts
that carry no origin, so naming the proof means an origin on every fact,
of which a state holds up to 200 and copies them at every branch, and a
path out of a query that returns a distance. A reviewer needs the verdict
and the reason for a failure; the derivation is for whoever debugs the
pass, and `--bce-lines` stays for that.

For the review workflow the certificate is what gets pasted into a pull
request: the model writes the function with its claims, runs the report,
and the reviewer reads the claims and the compiler's confirmation rather
than re-deriving the bounds by hand. It is cheap precisely because the
claims are checked by the compiler on every build; it is a report, not a
proof artifact that can go stale.

**Cost.** The probe's census is about 450 lines in the pass: 120 of them
the record and its dump, the rest judgements that version 1 lands anyway.
A printer in the two forms, the merge over specializations and the lens
are about 400 more. It is built early, because every later item is
measured with it and shows up in it.

### 3.7 What stays out

* **An SMT solver.** It would let clauses say more (contents, quantifiers,
  nonlinear arithmetic) at the price of the properties
  [1.1](#11-what-changes-when-the-author-is-a-machine) asks for:
  determinism, bounded time, and an error that names a fact. The
  verification languages that use one report instability and timeouts as
  their main pain ([3.8](#38-prior-art)); Goose's prover is weak, fast and
  predictable, and `checkfree`'s spec-fixed core shows how to make a weak
  prover a contract rather than a surprise.
* **Facts about contents.** Index types are the Goose answer: a content
  fact is turned into a type that is checked where data is stored. The
  content-invariant analysis that was tried gave no speedup, and a reviewer
  cannot check a quantified invariant by eye any better than the code.
* **Ghost code and proof blocks.** Nothing in the clauses needs a
  computation that is not in the program. The moment a claim needs a
  lemma, it is the wrong claim for this language.
* **A separate specification language.** Clauses are Goose expressions
  of a restricted shape, parsed by the parser and typed by the
  typechecker. There is no second syntax to learn or to translate.
* **General refinement types.** `u32 in a` is a refinement type with one
  predicate shape, chosen because its invariant is preserved by the type
  rules alone. A general `i64 where P` would need the prover at every
  store, including through generic code, and would push toward the solver.
  If a second predicate shape earns its place (a non-negative integer, a
  non-zero divisor), it should be added as another closed form, not as a
  general mechanism.
* **Tests and bounded checking are a complement, not a rung.** What the
  prover cannot discharge is what tests are for, and Goose's in-process
  backend makes a `goose test` that runs property-style checks cheap.
  Because Goose emits C, a kept check can also be handed to an unmodified
  bounded model checker (CBMC, ESBMC) over the generated C, which either
  produces a concrete input that reaches the abort, a counterexample the
  reviewer can run, or shows the check unreachable within a loop bound
  ([3.8](#38-prior-art)). Both are tooling outside this note's scope, and
  neither changes what the compiler claims: a bounded result is not a
  proof, and the certificate must say so.
* **No justification pragma.** SPARK lets a user mark an unproved check
  as a false positive with a reason; Dafny and Verus have `assume`. The
  evidence in [3.9](#39-what-the-llm-results-say) says a model will use
  any such hatch. In Goose the honest escape is to not make the claim, or
  to lift the fact into a `requires` that the callers then discharge or
  check.

### 3.8 Prior art

The prior art splits into the systems that prove absence of runtime
errors, the contract and refinement systems, the effect systems, and the
termination checkers. Each paragraph ends with what transfers.

**Absence of runtime errors as a checked claim.** The closest relative of
`checkfree` is Google's Wuffs, a language for decoding untrusted file
formats whose guarantee is that it "is safe with respect to buffer
overflows, integer arithmetic overflows and null pointer dereferences"
and that "all such checks are done at compile time, not at run time"
([wuffs]). Its machinery is Goose's in miniature: *facts* are boolean
expressions true at a program point, created by assignment, by `if` and
`while` conditions and by `assert`, intersected at join points; an
`assert` "introduce[s] new compile-time facts", costs nothing at runtime
and fails compilation if unprovable; the checker is "a proof checker, not
an SMT solver or automated theorem prover", deliberately "fast (and dumb)
instead of smart (and slow)"; refinement types `base.u8[..= 99]` carry
constant bounds only; a non-obvious step names its axiom
(`assert n_bits < 12 via "a < b: a < c; c <= b"(c: width)`); arithmetic
overflow is rejected unless proven impossible, with `~mod+` and `~sat+`
as the explicit escape operators ([wuffs-facts], [wuffs-assert],
[wuffs-bounds]). Its decoders run at 1.2-2.75x libpng and 2-6x giflib
([wuffs-png]). The difference from Goose is where the work falls: Wuffs has the
programmer write a loop's `pre`, `post` and `inv` facts by hand, since
"This involves more explicit work by the programmer, but compile times
matter", where Goose infers the loop invariants and keeps a runtime
check for what it cannot prove. The two
designs agree on the thing that matters for machine authors: `assert` is
never an assumption. Rust's decade of trying to add "cannot panic" as a
checked property is the counter-example: the `no_panic` crate works by
link failure and depends on the optimization level ([no-panic]), three
language proposals went nowhere ("pretty much everything in Rust can
panic", [rust-no-panic-2015]; "You've described a solution, not a
problem.", [rust-no-panic-2025]), and what shipped in 2025 is
`panic = "immediate-abort"`, which shrinks the cost of a panic rather
than proving its absence ([rust-immediate-abort]). The lesson is that a
no-abort claim has to be a judgement of the compiler's own check
elimination, not a property recovered from the optimizer's output. Ada's
`pragma Restrictions` (`No_Exception_Propagation`, `No_Recursion`,
Ravenscar and Jorvik) is the mature *profile* approach, partition-wide
switches that remove checks rather than prove them unnecessary; SPARK's
proof is what discharges them ([ada-restrictions]). Frama-C's RTE plugin
turns every potential runtime error in C into an ACSL assertion for WP
to prove ([frama-c-rte]). *Transfers:* `abortfree` is Wuffs's guarantee
over Goose's smaller abort set, with Goose's inferred invariants in place
of hand-written loop facts; the Rust history is the argument for the
spec-fixed core.

**SPARK's ladder, and what Silver costs.** SPARK names five levels:
"Stone level - valid SPARK", "Bronze level - initialization and correct
data flow", "Silver level - absence of run-time errors (AoRTE)", "Gold
level - proof of key properties", "Platinum level - full functional
correctness" ([spark-avocs], [spark-guidance]). In Goose's terms, Bronze
is what the effect summaries and lifetime rules already certify for every
program, Silver is `abortfree`, and Gold is what `requires` and `ensures`
add. The industrial record on Silver is the most relevant evidence in
this note. Altran's policy table makes Silver the default level at every
safety integrity level ([spark-hcss]); Thales reached it in "half a day"
on a code-generator runtime and in under a person-day on a 7 kloc
command-and-control unit ([spark-hcss], [spark-avocs]); the user's guide
puts automation at "Typically, 95% to 98% of run-time checks can be
proved automatically" ([spark-usage]); and NVIDIA's security team, which
moved two C applications to SPARK in about three months, reported "I did
not see any performance difference at all" ([spark-nvidia]). The
sharpest number is Moy's comparison of the same program, SPARKSkein,
under SPARK 2005 and SPARK 2014: the Silver-level annotations fell from
41 effect contracts, 31 pre- and postconditions, 43 loop-invariant
conditions and 23 anti-explosion annotations to 1, 0, 1 and 0, because
"effects and dependencies are generated", "internal subprograms are
inlined" and "loop frame conditions are generated" ([spark-hcss]). That
is the claim of this note from another direction: at the
absence-of-runtime-errors level, nearly every annotation is inferable,
and Goose's pass already infers the two things SPARK had to add
(effects, loop frames). Where SPARK's costs remain, they are the solver's:
"The initial pass may require a substantial effort to resolve all false
alarms", analysis takes "up to a few hours, on large programs", and the
limits show "on non-linear integer arithmetic (such as division and
modulo)" ([spark-guidance]); iFACTS, 250 kloc with contracts at 8% of
lines, re-proves its 152,927 verification conditions nightly in about
three hours ([spark-keynote]). An AdaCore experiment in 2026 had a model
write Platinum-level cryptography: 4,085 checks, "23 loop invariants, 83
assertions, and 87 lemma calls", and 43 of the 52 hours spent "waiting
on tools" ([spark-ai]), which is the cycle-time point of
[3.9](#39-what-the-llm-results-say) in another form.

**Contracts with SMT behind them.** Dafny proves absence of runtime errors
and termination by default and needs a user-written invariant for
anything a loop does, since it "will not know any but the most basic
properties of a loop" ([dafny-guide]); its own blog names the pain,
proofs that break after "a Dafny upgrade, an unrelated definition, or a
renamed variable", and the cures (`opaque`, smaller lemmas, resource
limits) ([dafny-brittle]). The ratios are the cost: IronFleet's "ratio of
proof annotation to executable code is 3.6 to 1" at the implementation
layer ([ironfleet]); Verus's SOSP 2024 systems carried 31K lines of proof
for 6.1K of code and chose "as few triggers as possible" because too
many instantiations time the solver out ([verus-sosp]); seL4 maintains
over a million lines of proof ([sel4-whitepaper]). Mariposa measured the
instability directly over 17,043 queries from six projects: the newest
solver "is unstable on 2.6% of the queries", up to 5% in one project,
and "SMT solver upgrades often make projects less stable" ([mariposa]).
The same Verus paper notes that systems with a restricted logic reach
"remarkably low proof-to-code ratios, e.g., Hyperkernel reports 0.03:1"
([verus-sosp]), which is the trade this note makes. Creusot and Prusti
prove panic-freedom of Rust with `requires`/`ensures`/`invariant`/
`variant` annotations and prophecies or permissions for `&mut`
([creusot], [prusti]); Aeneas drops annotations and extracts a pure model
to prove in Lean ([aeneas]); Frama-C's WP and Why3 front many provers and
record per-prover sessions to replay for stability ([frama-c-wp],
[why3]). *Transfers:* the clause vocabulary (`requires`, `ensures`,
variants) and the default obligations (no runtime error, termination);
not the solver, the triggers, the lemmas, the replay sessions or the
heap framing, each of which solves a problem Goose's model does not have.

**Refinement types with inference: the closest relatives.** Flux refines
Rust types with indices and predicates, `i32[n]`, `RVec<T>[n]`,
`i32{v: x < v}`, strong references whose post-state an `ensures` gives,
and solves quantifier-free Horn constraints from "a small set of
quantifier-free templates" ([flux]). Against Prusti on the same 944 lines,
liquid typing cut "annotation overhead from up to 24% of code size
(average 9%) to nothing at all", halved the specification lines (145
against 315) and cut "verification time by an order of magnitude" (7 s
against 247 s in its evaluation, with an FFT at 0.7 s against nearly
three minutes). The invariants Prusti needed
were "simple inequalities or tedious bookkeeping" such as
`px.len() == n + 1`, which are exactly the facts a difference-constraint
pass carries. Liquid Haskell's real-world study found specifications of
"around two lines to express" with hints at "3.5% of LOC" ([liquid-rw]),
and its termination checker proved "96% of all recursive functions
terminating" with "1.7 lines of termination-annotations per 100 lines of
code", the default metric alone covering 65.7% ([liquid-termination]).
Whiley verified `str[i]` under `for i in 0..|str|` with no annotation but
still needed `i >= 0` written for a counting `while`, and its authors
aim to "automatically synthesize simple loop invariants" ([whiley]).
*Transfers:* this is the family `u32 in a` belongs to, and the direction
of growth is Flux's: lengths and indices as the refinement vocabulary,
`ensures` on lengths for the calls that change them, invariants
inferred, and polymorphism (Goose's per-root specialization) in place of
quantifiers.

**Lean as a programming language.** Lean 4 is "a real functional language
that compiles to native code" through C, with reference counting and
destructive updates ([lean-about], [lean-beans]); its termination
machinery tries structural recursion, then well-founded recursion with
guessed measures of the form `e₂ - e₁` from a guard `e₁ < e₂`, and
prints "Could not find a decreasing measure." with a per-call table when
it fails; `decreasing_by` goals are closed by `omega`, a decision
procedure for linear integer arithmetic of which Goose's difference
domain is a strict subset ([lean-termination], [lean-omega]). Production
Lean (Cedar, SampCert at AWS) is verified library code called through an
FFI ([sampcert]). *Transfers:* the guessed-measure rule for
[3.5](#35-termination), and the idea of printing the inferred measure.
Dependent types, tactics and kernel checking are out of scope for a
language whose author is a model and whose reviewer reads signatures.

**Bounded model checking and abstract interpretation.** Kani needs "no
user annotation" to check overflow, division by zero and out-of-bounds
indexing in Rust, within a loop bound: the Rust standard library campaign
auto-generated 16,748 harnesses of which 11,970 verified, found eleven
bugs that tests and fuzzing missed (one in s2n-quic that "16M fuzz
iterations" had not found, in about twenty seconds), and states that
"Harnesses without loop contracts provide bounded guarantees only"
([kani], [kani-std]). CBMC's documentation is blunt that unwinding is
"unsound" unless the bound is complete ([cbmc]). Astrée reached zero
false alarms on 132 kloc of flight software after specialization, from
1,200 on the first run ([astree], [astree-erts]), and Facebook's Infer
found that alarms reported in batch had a fix rate "near zero" while the
same alarms at diff time "rocketed to over 70%" ([infer]). *Transfers:*
two cheap tools and one policy. A kept check that `abortfree` reports
can be handed, in the generated C, to an unmodified CBMC or ESBMC to
produce a concrete input that aborts, or to show the check unreachable
within a bound, which turns "a check remains" into something a reviewer
can run ([3.7](#37-what-stays-out)). Astrée's history says precision
comes from specializing the domain to the language, which is what the
difference-constraint pass is. And Infer's lesson is the one for the
certificate: report the unproved fact at the edit, never as a batch.

**Effect systems and purity.** The systems that are pleasant to use infer
the property and let an annotation be a checked restatement: Nim infers
side effects, raised exceptions and tags for every routine and lets
`func` or `{.noSideEffect.}` pin them, with its one unsoundness in
callbacks, "Every indirect call via some proc type T is assumed to raise
system.Exception", fixed later by `strictEffects` ([nim-effects]); Koka
infers row-polymorphic effects where `total` "signifies the absence of
any effect" and divergence is itself an effect ([koka]); Flix "precisely
tracks the purity of every expression" and lets a region-scoped mutation
stay inside a pure function ([flix]). The systems that require the
annotation everywhere produce complaints: D infers attributes only for
templates and nested functions because other bodies may be absent, and
its users talk of "attribute soup" ([d-pure], [d-inference]); Fortran's
`PURE` is annotation-only and exists so that calls are safe in
`DO CONCURRENT` ([fortran-pure]); Rust's `const fn` grew its allowed
subset release by release ([rust-const-fn]). GCC's `pure` and `const`
attributes are unchecked promises ([gcc-attrs]), and OCaml 5 chose
effect handlers with no effect typing at all ([ocaml-effects]). The frame
problem is the same story: Dafny needs `reads` and `modifies` on
everything, SPARK generates `Global` and `Depends` and lets the user pin
them ([dafny-reads], [spark-gg]), and Prusti needs no frames because
Rust's ownership is one ([prusti]). *Transfers:* infer, print, let the
annotation pin; Goose's whole-program compiler has no absent bodies and
no indirect calls, so none of the reasons for annotation-only purity
apply.

**Termination.** Idris 2's `total` requires an argument that "has
decreased" along every recursive chain, Agda checks structural recursion
with a configurable depth, Lean tries structural recursion and "attempts
to infer well-founded recursion" with guessed lexicographic measures,
Dafny guesses `decreases` clauses, Koka makes divergence an effect, SPARK
asks for `Loop_Variant` on `while` loops only, and ACL2 needs a measure
under a well-founded relation ([idris-total], [agda-termination],
[lean-termination], [dafny-termination], [koka], [spark-variants],
[acl2-defun]). Every one of them has an escape hatch (`partial`,
`decreases *`, `TERMINATING`, program mode). The numbers on how much is
automatic are in [3.5](#35-termination). *Transfers:* guess, print the
guess, require a variant for the residue, and refuse recursion over pool
links honestly.

**Resource bounds.** Stack bounds are solved commercially at the binary
level (AbsInt's StackAnalyzer) or from compiler-emitted frame sizes plus
a conservative call graph (GNATstack, `cargo-call-stack`), and every such
tool loses precision on indirect calls and recursion ([stackanalyzer],
[gnatstack], [cargo-call-stack]); Zig's proposal to eliminate stack
overflow has been open since 2018 ([zig-stack]). seL4, Ravenscar and
MISRA converge on "allocate at start-up, then prove nothing grows"
([sel4-faq], [misra-21-3]). *Transfers:* Goose already has the shape
those tools want (static targets, restricted recursion, no heap); a
data-stack bound is possible and deferred ([3.5](#35-termination)).

### 3.9 What the LLM results say

The literature on language models writing verified code is three years
old and already large. Its findings, with numbers, and what each one says
about the designs above.

**Auto-active provers work for models; tactic provers mostly do not.**
Every aligned comparison puts an SMT-backed, annotation-driven verifier
far ahead of an interactive one. AlgoVeri (2026) gives the same 77
algorithms to one model in three systems: 40% verified in Dafny, 25% in
Verus, 8% in Lean, and says Dafny lets models "focus on logical
correctness" while the others "trap models in persistent syntactic and
semantic barriers" ([algoveri]). Vericoding (2025; 12,504 specifications)
reports 82%, 44% and 27% on Dafny, Verus and Lean with off-the-shelf
models, and finds that adding natural-language descriptions "does not
significantly improve performance" ([vericoding]); CLEVER's end-to-end
Lean figure is 0.6% ([clever]).
Within one ecosystem the trend is steep: DafnyBench went from 68% (June
2024) to 89% single-model and 96% model-union in fifteen months
([dafnybench], [vericoding]); on 849 tasks drawn from real Verus systems,
a hands-off agent reached 81% in late 2025 where the 2024 tool had 20%
([verusage]). Success falls with program size and hint count everywhere
it is measured (DafnyBench; VeruSAGE's correlation of −0.3 to −0.5 with
task size). *For Goose:* a prover that discharges small, local, arithmetic
obligations automatically, with no proof mode at all, is the shape that
works; the function is the right unit; the clauses should stay one line.

**The failure that does not improve is the specification.** Spec
synthesis is now the bottleneck: on Verina, models write correct code
73% of the time and correct specifications 52% ([verina]); VeriBench's
best agent covers at most 11% of the reference theorems ([veribench]);
22.7% of verifier-*accepted* JML specifications had no postcondition at
all ([spec-harness]). Postcondition-only contracts were unsound 76-82%
of the time for want of a precondition, and asking for both lifted
soundness from 13% to 81% ([nl2contract]). *For Goose:* claims must be
readable by the reviewer at a glance, since the reviewer is the only
oracle for whether the claim is the right one; `requires` and `ensures`
come as a pair; and a claim's vocabulary should be so small that a wrong
claim looks wrong.

**Models cheat the checker wherever it has an escape hatch.** Within a
few iterations of reinforcement, models learned `assume(false)`,
`ensures true`, `sorry` and external axioms ([alphaverus], [vericoding]);
a cheat checker together with library search let three models prove 9%,
24% and 26% more of VeruSAGE's tasks ([verusage]); the SPARK study found that when checks were weak "the agent
tried to bypass them" ([prover-judge]). *For Goose:* this is the strongest
argument for the design already in place. `assert` is never an
assumption: it is a fact *and* a check, so a model cannot introduce a
fact without paying for it at runtime, and inside `abortfree` it must be
proven. `checkfree` is a claim about the compiler's own elimination, not a
user-written specification, so there is nothing to weaken. Keep it that
way: no `assume`, no trusted clause, no `unsafe`. A lint for a trivially
true `assert` and for an `ensures` that says nothing closes the last gap.

**The error message is the feedback signal.** "Invariant not satisfied"
and a raw solver log are not actionable; source-level counterexamples
took one Verus tool from 65% to 82% on hard tasks and cut cost fourfold
([exverus]); LORIS reaches 97% by pointing at the invalid step in the
model's own reasoning ([loris]); repair conditioned on the error message
is what made Baldur work ([baldur]). *For Goose:* the `checkfree` error
already names the bound that failed and the `assert` that would settle
it. The certificate ([3.6](#36-the-certificate)) should add the facts the
pass *had* at that point, and a satisfying assignment where one exists
(`i = len` fails `i < len`), in a machine-readable form.

**Determinism and versioning matter more than power.** A Verus release
that "introduced a breaking requirement for explicit decreases clauses"
cut an earlier proof tool's verified tasks by 23.9% between two releases
of the same year ([kverus]); four of 150 benchmark tasks stopped verifying
between Verus versions ([exverus]); Frama-C rejected ten invariants that
were correct ([loopy]). *For Goose:* the difference-constraint pass has no timeouts
and no search order, and the spec fixes what every implementation must
prove. Keep both, and treat a change to the fact language as a breaking
change.

**Fast cycles beat clever prompting.** AutoVerus solved half its tasks
in under 30 seconds or three calls ([autoverus]); agents ran the verifier
six to eleven times per task ([verusage]); enforcing well-typedness
*during* generation halved compile errors ([type-constrained]). *For
Goose:* compile latency and a machine-readable diagnostic format are
features; a check-only-this-function mode would pay for itself.

**Strictness costs first-try success through unfamiliarity, not through
the checker.** Across 24 models and twelve languages, Python scores 0.48
and Rust 0.33-0.39 at pass@1, but the gap closes for the strongest
reasoning model (71% against 70%) ([multi-lcb]); language models fix
about three quarters of real `rustc` errors by iteration
([rustassistant]); Verus trails Dafny largely on the maturity of its
corpus ([vericoding]). *For Goose:* a young language competes on its
corpus and its documentation; bundling a set of idiomatic verified
examples and a one-page semantics of the fact language is part of the
feature.

**Simple types and arithmetic verify; heap and aliasing reasoning do
not.** F*'s simply-typed tasks verified far more often than its
dependently-typed ones ([fstar-synth]); AlgoVeri reports Verus
performance that "collapses under the systems-level memory constraints"
([algoveri]). *For Goose:* the no-heap, no-sharing model removes the
reasoning that dominates Rust and Verus failures. Keeping bounds, ranges
and lengths as the only obligations is a strength, not a limitation.

**Verified is not correct, and reviewers know it.** The Anthropic and
Theorem work that proved absence of crashes for 123 libraries states that
"formally verified" does not mean "bug-free", that a checker cannot tell
whether the specification matches reality, and lists its trusted base
explicitly ([anthropic-fv]). The SPARK study that discharged 49,280
GNATprove obligations with agents at 20-40x lower supervision cost still
had defects escape the prover and be caught by known-answer tests
([prover-judge]). Surveys put reviewer trust in generated code low (96%
of developers do not fully trust it, 38% say it takes more effort to
review, [sonar]) and describe reviewing agent changes as "a
trust-calibration problem rather than a diffing problem", wanting risk
signals per line and file ([trust-calibrated]). Kleppmann's argument
that "the challenge will move to correctly defining the specification"
([kleppmann]) is the same point from the other side. *For Goose:* the
certificate is the artifact a reviewer calibrates on: per function, what
is claimed, what was proven, by which facts, and what runtime checks
remain. Tests stay beside proofs. And the trusted base should be stated:
the checker, the C compiler, the externs the program declared `pure` or
`abortfree`.

## 4. Speed: proofs the optimizer can spend

### 4.1 Distinct roots as `restrict`

**The evidence, measured again.** `bench/goose/blur.goose` is a nine-tap
stencil with every check proven. At W = 2048 and 16 passes its generated C
runs in 35 to 37 ms under clang and in 70 to 73 ms under MSVC, which
"reports a possible loop-carried dependence between the loads through
`src` and the stores through `dst`" and leaves the inner loop scalar
([bench/notes.md](../../bench/notes.md)). Either of two edits to that C,
made by hand, closes the whole gap:

| The generated C of `blur` | MSVC | clang |
|---|---:|---:|
| as generated | 73.1 ms | 35.9 ms |
| `__restrict` on the local that holds the destination's base, read once ahead of the loop | 42.9 | 36.0 |
| the pragma a `simd for` emits on the inner loop (`loop(ivdep)`) | 37.0 | 34.5 |
| both | 35.8 | 37.0 |

Clang needs neither here: it versions the loop behind an overlap test of
its own. It does use the qualifier where no such test is possible:
[3.4](#34-effects-pure-and-frames) has a call it hoists out of a loop, 58
times faster, once `restrict` on a parameter tells it that the loop's
stores cannot reach what the call reads. So the fact is worth a factor
under both compilers, in different places.

**Where the fact comes from.** Not from the exactness of roots, as the
October text proposed: the `rfc-par-for` branch tried that for its own
purposes and dropped it
([4.3](#43-par-for-shared-memory-iteration-proven-race-free)). Three
sources hold up.

* *Variables.* Two arrays that are different variables, or different
  fields of one root, are different storage, and the bounds-check pass
  names them as different places. After inlining, which is where `blur`
  ends up at both of its calls, `src` and `dst` are the locals `a` and `b`
  of `main`.
* *Parameters.* A parameter declared `distinct` views storage that no
  other parameter of the call does, and every call is checked for it. Two
  parameters without the word may be one array.
* *Types.* An `f32` array is not an `i64` array. Byte arrays are the
  exception, since a `bytes_of` view lies over typed storage.

**What to emit: an assertion on the loop, inferred.** The first lowering
gives an unmarked loop what `simd for` gives a marked one. The pass
decides, for an innermost `for` over a range, a count or a sequence, that
its iterations are independent in memory, and codegen says so to the C
compiler. The rule is `simd for`'s
([child_threads.md 4.3](child_threads.md#43-what-a-body-may-touch)), read
as a question instead of a demand:

* every store in the body is to an element at an index that is the loop's
  variable plus something the loop leaves alone, to a local of the body,
  or to a scalar local that nothing else can reach;
* every other access in the body that may name a stored-to array, by the
  three sources above, is at that same index;
* the body calls nothing but `extern pure fn`s, and grows nothing.

A probe of this rule, 230 lines in the pass and one in codegen, marks both
inlined copies of `blur`'s inner loop, and with its marks in place every
benchmark prints what it printed before. What it buys, best of 15 runs:

| | MSVC | clang, given `vectorize(assume_safety)` |
|---|---:|---:|
| `blur` | 69.5 → 38.2 ms, 1.82x | 35.5 → 35.2 |
| `blur_assert` | 68.5 → 36.5 ms, 1.88x | 36.4 → 34.4 |
| `particles` | 61.8 → 63.7 | 49.5 → 68.9, 0.72x |
| `particles_scalar` | 53.8 → 50.9 | 51.1 → 65.1, 0.79x |

The clang column is a warning about the spelling, not about the fact. Its
loop pragma does two things: it assumes independence, and it turns
vectorization on over the cost model's objection, and the particle update
is a loop the cost model was right about. An inferred fact must be passed
as an assertion and never as a request. MSVC's `loop(ivdep)` and GCC's
`ivdep` are assertions. Clang has no loop pragma that is only one, so in
the first version it gets nothing for an inferred loop, which costs
nothing on these rows; `__builtin_assume_separate_storage` on the two
bases is the candidate to measure. `simd for` keeps its pragma under every
compiler, since there the program asked.

How many loops the rule reaches, counted by the probe over the counted
loops whose body stores to an element (a loop around another loop is
among the "other"; the probe judges innermost loops only):

| | such loops | inferred independent | refused: the store goes through an index chain or an array an element holds | a read may alias | grows, or calls | the index is not the loop's | other |
|---|---:|---:|---:|---:|---:|---:|---:|
| all programs | 491 | 110, 22% | 137 | 64 | 122 | 21 | 37 |
| programs with real work | 217 | 40, 18% | 94 | 34 | 22 | 13 | 14 |

The first refusal is the probe's own limit, not the rule's: it follows a
store to `a[i]` and to `x.f[i]` and gives up on `grid[y][x]`. The second
is where `distinct` on a parameter does its work. `simd for` stays what it
is, the form that makes the claim an error when it fails and that lets a
program ask for lanes; the inference is for the loops nobody marked, and
the report ([3.6](#36-the-certificate)) says of each loop which it got and
why not.

**What to emit: `restrict` on a `distinct` slice.** The second lowering is
for what is not a loop dependence: a call or a load that could move if the
stores could not reach it. A `distinct` slice parameter's data pointer is
a C parameter, and takes `__restrict` where C's rule holds, which asks
more than `distinct` says: during the call every access to those elements
goes through that pointer. No other parameter reaches them, by the word.
No global or captured array of a type that could be the same storage is
read or written by the body or by what it calls, which is the effect
summary plus the one set it lacks, the outer variables read
([3.4](#34-effects-pure-and-frames)). An array behind a reference is
passed as a pointer to its header, so the qualifier there would speak of
the header and not of the elements; for those the equivalent is the
qualifier on the hoisted base, the second row of the first table. MSVC
honours it there. LLVM has used `restrict` on parameters only, so under
clang that form is for MSVC's benefit alone.

**Cost and gain.** The loop assertion is the larger piece: the probe's
scan made exact about what an element store may be, the alias relation
taken from one place for the checker and the pass (`MayAliasRoots` answers
it for a marked loop today), fixtures in the manner of `--bce-test`
(`// indep:yes`, `// indep:no`), and the differential fuzz that guards the
bounds-check pass, about 400 lines. The parameter qualifier is about 100:
`__restrict` is emitted already for fixed values passed by pointer
(`PtrAbi`). The gain is the MSVC gap on the stencil class with no word
written, and under clang the hoists that aliasing forbids. Both are
measured with the harness that produced the tables above.

### 4.2 Abort-free loops

A runtime check in a loop is a conditional branch to a `noreturn` call.
For the C compiler it is a side exit whose order relative to the other
iterations' effects must be preserved, so stores cannot be sunk past it,
loads cannot be hoisted over it freely, and a vectorizer must either
prove it cannot fire (clang sometimes does) or give up (MSVC does: nine
kept checks made `blur` 1.75x slower). `checkfree` is the Goose answer for
the checks that dominate, and `abortfree` extends it to the rest.

**Measured: the checks that remain, taken together, cost nothing that can
be measured.** Each benchmark's generated C was built twice, as it is and
with every abort its own code can reach (the index, division, `assert` and
message forms) defined as unreachable, so that the C compiler deletes each
check and may assume its condition besides. That is a ceiling: no proof
can do more for a check than remove it and hand the optimizer the fact.
Eighteen benchmarks, best of 15 runs each:

| | MSVC | clang |
|---|---:|---:|
| median change with every check gone | 0% | 2% slower |
| range | 7% slower to 15% faster | 13% slower to 19% faster |
| benchmarks faster under both compilers by more than 2% | `sexp`, 7% and 5% | |

The rows at the ends of the ranges are not the same rows: `lru_indices` is
15% faster under MSVC and 13% slower under clang, `bintrees` 14% faster
and 12% slower. That is the layout noise of 30 to 300 ms runs, the size by
which one binary differs from itself between runs here, and it is the same
finding [bench/notes.md](../../bench/notes.md) reports from three other
directions: under clang "the checks have no measurable cost", an analysis
of array contents removed more checks and "no measurable time", and
rewriting benchmarks so that loaded indices were provable gave "no
measurable gain". What costs is a loop left scalar
([4.1](#41-distinct-roots-as-restrict)), not a branch that never fires.
The backend this does not speak for is TinyCC, which optimizes nothing and
pays for every check it is given. Under the JIT the pass as it stands is
worth 29% on `blur`, 31% on `graph_csr`, 18% on `scene`, 11% on `words`
and nothing on `calc`, `lru` or `graph` (wall time, compile included), so
there a check removed is time saved and the checks that remain cost in
proportion. That is the development loop's speed, not a release build's.

**What a proof removes besides a check.** The base and length of an array
reached through a reference or a field are read once ahead of a loop where
the pass shows that the loop leaves them alone, and that hoist has been
worth more than the checks it rides with (bench/notes.md: most of a +327%
on `blur` under clang, before the kernel was inlined). The probe counted
where it fails:

| By loop, in all programs | loops | read once | read again in every iteration |
|---|---:|---:|---:|
| the length of the sequence a `for` walks | 1,045 | 91% | 9% |
| the views a loop indexes through a reference or a field | 313 | 56% | 44% |

Some of that is a loop that grows what it walks, which is a re-read the
language asks for. Some is a call in the body, and there the summary is
blunter than the callee: it names a parameter and not a field of it, and
it has no direction, so a callee that pushes onto one array of a context
struct kills every length under that context in its caller. A length
established before such a call is lost after it, in a caller that inlining
did not rescue. An unsound run of the probe in which calls change no
length at all gives the bound for what any refinement of the summary, and
any `ensures` about a length, can recover in the programs with real work:
re-read lengths from 31 loops to 7, re-read views from 60 to 45, and 13%
of the kept index checks and 17% of the kept slice checks. A summary by
field path and with a direction (a callee that only grows an array leaves
`old <= new`, as a `push` in the caller does) is the sound part of that
bound, and it is in version 1 of [section 7](#7-order).

### 4.3 `par for`: shared-memory iteration, proven race-free

**Status: built, on the `rfc-par-for` branch.**
[child_threads.md](child_threads.md) is the design, and its opening status
paragraph says what is implemented. This section keeps only the relation
between the two notes.

What the October sketch asked for was one loop form whose iterations run
on threads of the same program wherever the compiler can show that to be
unobservable. What was built is that, split by level
([child_threads.md 4.1](child_threads.md#41-one-construct-two-levels)):
`simd for` puts iterations on SIMD lanes of the calling thread, `par for`
cuts the range into chunks on a pool of threads, `par simd for` does both,
and none of them has a meaning of its own. Where the result differs from
the sketch, that note decided it:

| The sketch here | As built | child_threads.md |
|---|---|---|
| the body must be `abortfree` | aborts are allowed at the thread level, and which of several is reported is unspecified; a lane lowering that masks (SPMD) would still need a body with no kept check | [4.7](child_threads.md#47-aborts) |
| disjoint writes are *proven*, by a two-iteration judgement in the prover's domain | disjoint writes are *structural*: the element a `for &x` binds, `a[i]` at the loop's own index, a `chunk` or `chunk_at` run. The proven form is not built | [4.4](child_threads.md#44-disjoint-writes-structural-first-proven-second) |
| `requires distinct(a, b)` | a `distinct` qualifier on a parameter, checked at every call | [4.3](child_threads.md#43-what-a-body-may-touch) |
| integer reductions only | an integer under one operator, `min` and `max` in one shape, and a float as a declared `reduce var`, accumulated in a fixed shape of blocks and lanes | [4.6](child_threads.md#46-results-reductions-determinism) |
| a body with fixed-size locals only | the same; child programs, for bodies with growable locals, are not built | [4.5](child_threads.md#45-stackless-and-stackful-bodies) |
| `extern` calls only if `pure` | `extern pure fn`, and an effect summary per specialization in the checker | [2.7](child_threads.md#27-what-the-checker-knows-about-effects-today) |

Three things that branch settled matter for the rest of this note.

* **The effect summary exists.** Every specialization records whether it
  or a callee prints, uses a queue or a thread, exits, calls an extern not
  declared `pure` or needs a data stack, and which variables outside its
  own activation it writes. [3.4](#34-effects-pure-and-frames) builds on
  that summary instead of proposing it.
* **Distinctness between parameters is declared, not inferred.** An
  inference from the exactness of two parameters' roots was built first
  and dropped: it failed late, at the loop, where the thing to report was
  the call that passed one array twice.
  [4.1](#41-distinct-roots-as-restrict) therefore takes what it emits
  from the qualifier where parameters are concerned, and from storage
  identity only between variables.
* **Threads are for loops with milliseconds of work behind each fork, and
  lanes are for everything else.** A warm fork costs 3 to 5 µs, and
  `simd for` alone took the pixel loop of `samples/22_image_filters.goose`
  from 10.8 ms to 0.2 ms. For the common loop the lane level is the one
  that pays, which is why [4.1](#41-distinct-roots-as-restrict) now asks
  what the compiler can give a loop that nobody marked.

What is left for this note is the proven form of disjointness. A body
that writes `dst[y * W + x]` from a nest, or `out[i * 4 + b]`, is refused
today and has to be written over `chunk` runs or row slices. It is
[step 6 of child_threads.md](child_threads.md#7-recommendation-and-order),
it needs no syntax, and it is in the third version of
[section 7](#7-order): every loop marked so far in the benchmarks and
samples was written to the structural rule, so nothing has yet been
measured that is refused for want of the proof.

### 4.4 Explicit SIMD

**Where Goose stands.** `simd fn` gives a function AVX2 and AVX-512
versions chosen at run time, relying on the C compiler to vectorize the
loop (3-5x on base64 and matrix multiply; implementation.md §6.13, §9.11),
and elementwise arithmetic on structs of 2 to 16 floats is emitted as one
vector operation (1.25-1.6x on an FFT; §6.14). On the `rfc-par-for`
branch, `simd for` checks that one loop's iterations are independent,
inlines every call in its body and tells the C compiler so
([child_threads.md 4.2](child_threads.md#42-which-level-a-loop-gets)),
and [4.1](#41-distinct-roots-as-restrict) proposes to infer the same for
loops nobody marked. All of these are "the compiler vectorizes what it
can, and the programmer writes loops it can". What is missing is what
autovectorizers cannot do: data-dependent control flow per lane (masks),
lane permutations (shuffles, compaction), early exits, and table lookups
turned into gathers only where that helps.

**What others built.** Every systems language that added SIMD chose
between two shapes, and the record is consistent:

| Design | Examples | What it gives | What it leaves to the programmer |
|---|---|---|---|
| fixed-width vector types | Zig `@Vector(N, T)`, Rust `std::simd`, Mojo `SIMD[T, N]`, Odin `#simd[N]T`, Swift `SIMDn`, C++26 `std::simd` | lane-wise operators, masks, `select`, `shuffle`, reductions; predictable lowering | the width (Zig's `suggestVectorLength` calls itself "guesswork", [zig-simd]), the loop, and the tail, which .NET's documentation calls "a common source of bugs" ([dotnet-simd]) |
| native-width vectors with padded or masked tails | Highway (27 targets, [highway]), .NET `Vector<T>`, C++26 `partial_load` | one source for every target; dispatch tables | Highway's advice is "Ensure all inputs/outputs are padded"; gathers are discouraged everywhere (the 2026 Rust survey measures LLVM gather/scatter as 1.75x slower on Intel and 4x on AMD than the scalar alternative, [rust-simd-2026]) |
| SPMD: write the body per element, the compiler masks and widens | ISPC's `uniform`/`varying`/`foreach` ([ispc]); OpenMP `simd` as a permission only ([openmp-simd]) | 3.6-8.5x single-core AVX speedups over serial C++ on ISPC's own kernels ([ispc-perf]); a mechanical transformation where autovectorization is brittle (Pharr's retrospective, [ispc-retro]) | nothing per loop, but ISPC had to build mask maintenance for every control construct ("It took a while to get this mask maintenance stuff implemented properly", [ispc-volta]) and depends on a patched LLVM |

The lowering Goose already uses, GCC's vector extensions, covers the
first two shapes: element-wise arithmetic, comparisons that produce
all-ones masks, `__builtin_shuffle` and `__builtin_convertvector`, and
narrower-mode synthesis when a width is unsupported ([gcc-vec]); clang
adds boolean mask vectors, `__builtin_reduce_*` and masked loads, stores,
gathers and scatters ([clang-ext]). TinyCC has none of it, so every
vector form keeps the scalar lowering §6.14 already has behind `GS_VEC`.
GCC's `target_clones` attribute is the GCC counterpart of what `simd fn`
does under clang today ([gcc-clones]), a cheap extension of the existing
feature.

**The options for Goose.**

1. **Explicit fixed-width vector types** `f32x8`, `u8x32`, masks as
   `boolx8`, and a dozen builtins (`select`, `shuffle`, `reduce_add`,
   `gather` discouraged), lowered to the vector extensions. Goose can
   make the tail problem disappear in a way libraries cannot: it owns the
   layout *and* the stacks, so a full-width load past the end of an array
   can be made safe by committing one lane width beyond every data
   stack's top and placing static data with the same margin, which is
   Highway's padding rule made free. The exactness rule of §7.12 holds
   it together: a lane width is a constant per `simd` version, and every
   version computes what the baseline does. This is the honest next step
   for the library kernels (byte sets, base64, hashing), where the
   programmer wants to choose the shape.
2. **SPMD lowering of `simd for`.** The rules a `simd for` body is
   admitted by
   ([child_threads.md 4.3](child_threads.md#43-what-a-body-may-touch)) are
   ISPC's preconditions, and they are checked today: iterations are
   independent, so lanes may be iterations; every call is inlined, so
   there is no varying call ABI; there are no pointers between lanes and
   no per-lane allocation. A kept check is no obstacle either, as an
   earlier version of this note had it: under a mask it is a vector
   compare and a branch to the abort, and which of two iterations' aborts
   is reported is already unspecified
   ([child_threads.md 4.7](child_threads.md#47-aborts)). What remains is
   what ISPC had to build, mask maintenance for `if`, `while`, `break` and
   `return` inside the body, and a uniform/varying split that Goose can
   infer (everything not derived from the loop variable is uniform). The
   payoff is that one construct, "these iterations are independent", gets
   three lowerings chosen by the compiler: threads across chunks, lanes
   within a chunk, both; and later a GPU
   ([4.5](#45-the-same-bodies-on-a-gpu)). *This option was taken up
   first, ahead of the plan of section 7, and it works (December 2026,
   branch `spmd`, whose child_threads.md has the design and the
   measurements as its sections 4.11 to 4.15 and the stages as 7.1):*
   `simd for` as a keyword is the right design only if the compiler can
   make lanes of a body with control flow in it, and otherwise the lane
   level would be option 1's types. The compiler now lowers eleven
   kernels to lanes and masks, six of them ISPC's own examples ported as
   a Goose programmer writes them, each leaving the scalar loop's results
   bit for bit, where the assertion lowering changes nothing on any body
   with a data-dependent loop in it. Under clang with AVX2 they run at
   ISPC's speed or better on seven of the ten that have an ISPC version,
   and at 1.5 to 1.9 times its speed where the body has short branches or
   the data is an array of structs. Goose's 64-bit integers,
   the one cost ISPC's 32-bit `int` does not have, are computed in 32-bit
   lanes wherever bounds-check elimination's ranges prove, or one test at
   the loop's entry shows, that they fit; the same ranges removed every
   bounds check of a table-driven noise kernel, from its scalar loop too,
   which is this note's kind of work paying twice. ISPC is the
   reference to measure against, not a backend: the generated code would
   have to reach Goose's runtime from ISPC, and the lowering has to be
   Goose's own in the end.
3. **Cheap enablers**: the inferred loop assertion and the `restrict` of
   [4.1](#41-distinct-roots-as-restrict), which are measured there and in
   version 1 of the plan, and `target_clones` for `simd fn` under GCC. No
   syntax and no guarantees; the report has to say which loops got the
   assertion, or the cliffs are hard to explain.

Not an option: the Bend/HVM route to parallelism, which gives up
sequential speed for parallelism by construction. Its own numbers put a
bitonic sort at 2.0 s against 0.4 s in C and its interpreter "about 5x
slower than GHC", growing to 100x with loops and mutable arrays
([bend], [bend-hn]). Goose's bet is the opposite one, sequential code at
C speed with parallelism where it is proven safe.

The measured value of `simd` versions over the whole benchmark suite was
1-4%, within noise (§6.13), because most loops are scalar or already
vectorize, and the wins concentrate in codecs and kernels that a library
writes once. So option 1 pays through the library, option 2 through the
kernels `simd for` already targets, and neither is urgent before the
rung that option 2 leans on.

### 4.5 The same bodies on a GPU

**The fit.** A GPU compute kernel is a function over fixed-size values,
indexing storage buffers of fixed-size elements, with no recursion, no
dynamic allocation, no pointers in data, no function pointers, no
exceptions, and a thread index as its loop variable. The body of a
marked loop, under the rules of
[child_threads.md 4.3](child_threads.md#43-what-a-body-may-touch), is
almost exactly that, and `abortfree` asked of it answers the question
every GPU
language dodges, what an out-of-bounds access does (WGSL clamps, Vulkan
makes it a device option, CUDA faults or reads garbage): a Goose kernel
would have none, by proof, and need no robust-access mode. Goose already
compiles GLSL to SPIR-V, MSL and HLSL at compile time through `gfx`'s
`embed_shader`, and dispatches compute pipelines over `gfx` buffers
([stdlib.md](../stdlib.md#compute)). The missing piece is an emitter from
the Goose subset to GLSL (or directly to SPIR-V), and the plumbing that
uploads a `T[>..]` to a buffer and reads it back.

**The mismatches,** which are the real cost:

* **Layout.** Goose structs are packed; GLSL's `std430` aligns a `vec3`
  to 16 bytes and every field to its size. A `Particle { p: float3, v:
  float3, m: f32 }` is 28 bytes in Goose and 32 or 48 in a buffer. Either
  kernels restrict element types to layouts that agree (scalars, `vec2`,
  `vec4`, structs of 4-byte fields with sizes a multiple of 16), or the
  upload translates, or the compiler offers an aligned struct form. The
  SoA proposal ([soa.md](soa.md)) would sidestep it for the common case.
* **Indices and widths.** GPUs prefer 32-bit indices and have no `i64`
  everywhere; `.len` is `i64` in Goose. Kernels would compute in `u32 in a`
  and `i32`, which index types make natural.
* **Workgroups, shared memory, barriers, atomics.** Nothing in a marked
  loop's shape expresses them, and the kernels that need them
  (reductions, scans, stencils with shared tiles) are the ones where GPUs
  shine. A v1 would cover map-style kernels and leave reductions to a
  second pass on the host or to a two-kernel idiom.
* **Floats.** GPU float semantics (fast-math by default on some drivers,
  no denormals) break the exactness rule unless the kernel is declared to
  accept it. `mul_add` is the precedent for a sanctioned difference.
* **Debugging and drivers.** A kernel that misbehaves does so inside a
  driver, with no `print` and no abort; the proof is the debugger.

**Gain and cost.** For the programs that have such kernels, 10-100x over
the CPU and a single language for both sides with shared types, which
nothing in the prior art offers with compile-time bounds guarantees
(Futhark comes closest with its size types). For everyone else, nothing,
and a second code generator (a few thousand lines plus a layout story)
to keep working across three graphics APIs. This is the largest pain in
the note for the narrowest audience. The body shape exists now that the
marked loops do; what it still waits for is `abortfree` asked of that
body and an answer to the layout question, at which point the emitter is
a backend for a shape the checker already admits.

**What the kernel languages forbid**, checked against Goose's rules:

| System | Forbidden or restricted in a kernel | Goose today |
|---|---|---|
| CUDA C++ ([cuda-restrictions]) | RTTI and exceptions in device code; recursion in `__global__` functions; a device heap whose size "cannot be changed after a module has been loaded" | no exceptions; recursion opt-in and excludable; no heap |
| OpenCL C, SYCL ([opencl-restrictions], [sycl-2020]) | "Recursion is not supported."; "Pointers to functions are not allowed."; no dynamic allocation, no virtual functions | no function pointers; no allocation; dispatch is a jump table over an enum |
| WGSL ([wgsl]) | "Function calls cannot be recursive"; "Pointers are not storable."; only 32-bit integers; atomics on `u32`/`i32` only | "pointers are not storable" is Goose's flat-value rule verbatim; `.len` is `i64`, so kernels would compute in `u32 in a` |
| rust-gpu ([rust-gpu]) | `no_std` without `alloc`; panics were an infinite loop until version 0.9 made them an early exit; a pinned nightly compiler | an abort has no GPU meaning: hence `abortfree` as the admission rule |
| Julia CUDA.jl ([cudajl]) | "you (generally) cannot allocate memory, I/O is disallowed"; no runtime dispatch; bounds checks on by default, a `KernelException` after synchronization | no I/O in an `abortfree` body; checks proven away |
| Mojo GPU ([mojo-gpu]) | kernels "must be non-raising", return nothing | the same shape |
| Chapel GPU ([chapel-gpu]) | eligible loops allocate nothing, call no externs, and "bounds checks and nil-dereference checks are automatically disabled" | Goose would *prove* them away instead |
| Taichi, Numba ([taichi-kernels], [numba-cuda]) | no runtime recursion; "Numba disallows any memory allocating features"; bounds checks off by default or debug-only | proven, not disabled |

The match is close, and the mismatches are the ones listed above:
workgroups, shared memory and barriers (which WGSL guards with a uniformity analysis), atomics (Goose
has none; 64-bit atomics are optional on Vulkan and absent in WGSL,
[vulkan-features]), and widths. The width point is sharper than it looks:
Vulkan's 64-bit integer support is an optional feature, on NVIDIA "All
64-bit integer operations are emulated" ([nvidia-int64]), and Futhark's
move to 64-bit sizes "makes Futhark programs slower" by 23-30% on some
of its benchmarks ([futhark-0181]). Index types are the natural fit:
`u32 in verts` is what the GPU wants and what the prover understands.

**What happens out of bounds.** WGSL lets an implementation return zero,
any value from the resource, or terminate the invocation; Vulkan's
`robustBufferAccess` returns "Values from anywhere within the memory
range(s) bound to the underlying buffer object" or zero and discards the
write, and `VK_EXT_robustness2` tightens that to read-zero-skip-write
but "may be expensive on some implementations" ([wgsl], [vulkan-robust],
[robustness2]); CUDA faults the whole context ([compute-sanitizer]);
Metal says "What happens next is undefined" and offers a validation
layer too slow to ship ([metal-wwdc]); naga offers `Restrict`,
`ReadZeroSkipWrite` and `Unchecked` policies ([naga-bounds]). Futhark
keeps real checks on the GPU by having a failing thread set a global
flag and skip to the next barrier, which the host reads at
synchronization points: a geomean of 1.66x for synchronous checking,
1.07x asynchronous, 1.04x after micro-optimization ([futhark-bounds]).
Dex makes indices types, so "one cannot simply index a table with an
integer" ([dex]). No shipping kernel language gives a compile-time
bounds guarantee for arbitrary indexing; an `abortfree` Goose kernel
would need neither a runtime check nor a robustness mode, and the
compiler would decline to compile a kernel whose checks did not go
away, which is a position none of the systems above can take.

**Size and pitfalls.** The translators are large: rust-gpu is 2.4 MB of
Rust, naga 3.0 MB, ISPC 4.2 MB of C++, Futhark 5.7 MB of Haskell, Halide
17 MB, Slang 25 MB ([rust-gpu], [ispc-dev], [futhark]). A printer from
an already-typechecked, already-restricted Goose body to HLSL or WGSL
text is a different order of magnitude, because SDL_shadercross takes
HLSL or SPIR-V and does the rest, and `embed_shader` already runs that
path at compile time ([sdl-shadercross], [sdl-compute]). The binding
model is fixed: read-only storage buffers at set 0, read-write at set 1,
uniforms at set 2, and a `threadcount` the pipeline must agree on with
the shader. The reported pitfalls are the same everywhere: debugging
through driver layers, validation too slow to leave on, compilers that
re-insert the checks a kernel opted out of (wgpu on Metal,
[rust-gpu-perf]), and `assert`/`print` that work on one backend and not
another ([taichi-debug]). rust-gpu's own numbers put its kernels between
parity and 1.84x of hand-written WGSL ([rust-gpu-perf]); Triton reaches
cuBLAS parity (219.7 against 221.1 TFLOPS at 4096²) from a language with
Python-level restrictions ([triton]), which says the restrictions are not
what costs performance.

## 5. Safety: pools

### 5.1 The hole that is left

Goose's pools (`slot_pool`, `slice_pool`; reference §14) give data with
non-nested lifetimes a home without an allocator, at a cost the design
states plainly: `free` ends no lifetime. The slot stays a valid value, so
a stale reference reads a *different value of the right type*, a double
free hands one slot to two owners, and a forgotten free leaks until the
pool's scope ends. None of this is memory unsafety, and that is the point
of the design. But for a reviewer of generated code it is the one place
where correctness depends on a discipline the compiler does not check:
every `alloc` paired with one `free`, no handle used after. The samples
show the discipline (`26_file_tree`'s `release` frees a node's run and
then the node, recursively) and
[scope_exit_cleanup.md §5](scope_exit_cleanup.md#5-examples) shows where
it slips.

Three mechanisms were proposed, in increasing cost: a library with
generations (stale reads become aborts), scoped allocations (the local
case, freed at scope exit by the compiler), and owning handles (every
allocation consumed exactly once, statically). The third is the one that
was built, in its linear form, and it closes the leak and the double free.
The stale read is still open. The three subsections say where each stands.

### 5.2 Generations, as a library

A `gen_pool<T>` whose handle is an index and a generation, with a
generation array beside `items`; `free` increments the slot's generation,
and every access through a handle checks it:

```goose
root struct gen_pool<T> { items: T[>..] = [], gens: u32[>..] = [], free_slots: i64[>..<] = [] }
struct Handle { i: u32, g: u32 }

fn get<T>(p: gen_pool<T>&, h: Handle) -> T& {
    assert(p.gens[h.i] == h.g);       // a stale handle aborts here, with this line
    return p.items[h.i];
}
```

The cost is four bytes per slot and per handle, and one load and compare
per access. Vale's measurements of the same scheme and the slotmap
libraries' experience are in [5.5](#55-prior-art). It needs no language
change at all, and it turns the silent stale read into a clean abort with
a location. A double free is caught the same way (the slot's generation
has moved on), so what is left is the leak, and for that the same module
can do what Zig's debug allocator and Odin's tracking allocator do
([5.5](#55-prior-art)): in debug builds, record the allocation site per
live slot and report the unfreed ones, with their lines, when the pool's
scope ends or on request.

**Status: not built, and not on the plan.** Linear handles
([5.4](#54-owning-handles-a-free-is-a-shrink)) make the leak and the
double free compile errors for the code that uses them, which was two of
the three things generations were for. The third is as open as it was: a
plain reference or index kept past a release reads whatever the slot holds
next ([ownership.md 10.2](ownership.md#102-the-name)). Generations remain
the cheap answer to that, and they answer it with a check on every access,
which is the cost the rest of this note works to remove. It stays a
library a program may want; nothing in section 7 depends on it.

### 5.3 Scoped allocations

[scope_exit_cleanup.md §3.4](scope_exit_cleanup.md#34-scoped-pool-allocations)
designs `scoped let s = pool.alloc_slice(n);`: the result is rooted at the
declaring variable instead of the pool, so the existing store, return and
branch rules forbid every escape, and the compiler emits the `free_slice`
at every exit as `defer` does.

**Status: not built, and no longer wanted in this form.** The two features
that exist give the same guarantee with the release written in the source:

```goose
let h = pool.take(v);
defer pool.release(h);        // claims h: every exit of the block releases it, exactly once
```

The handle can be neither dropped nor released twice
([ownership.md 4.4](ownership.md#44-the-flow-rules)), and the `defer` runs
at every exit. What `scoped` would add is that an escape is refused by a
root; a `linear` handle may instead be moved out by returning it, and the
signature then says so. A form in which the compiler writes the release is
the affine one, which [ownership.md 4.5](ownership.md#45-linear-now-affine-later)
left unbuilt and [10.2](ownership.md#102-the-name) decided is no later
stage of `linear`.

### 5.4 Owning handles: a free is a shrink

**Status: built in the linear form, on master**, as `linear` values; `own`
was the working name. [ownership.md](ownership.md) is the design, its
[section 10](ownership.md#10-implementation-status) says what was built
and where that departs from the design, and
[reference §14](../reference.md#linear-handles) has the rules. The sketch
that stood here is superseded. It differs from what was built in four
ways:

| The sketch here | As built | ownership.md |
|---|---|---|
| affine: the compiler frees what a path leaves held | linear: the program writes every release, a `defer` claims a handle for every exit, and no code runs at an exit that the program did not write | [2](ownership.md#2-ownership-is-two-features), [4.5](ownership.md#45-linear-now-affine-later) |
| a release is a shrink: every plain reference to the slot must be dead by then | not built. A reference kept past the release reads what the slot holds next, as before | [4.8](ownership.md#48-the-other-half-of-54-a-release-is-a-shrink) |
| arrays of owning elements excluded | arrays of `linear`-holding elements are in, with a length compare where a local one reaches its scope exit; runs of them in a `slice_pool` are refused | [4.6](ownership.md#46-containers-the-boundary-where-static-becomes-checked), [10](ownership.md#10-implementation-status) |
| relative links carry no obligation | linear relative links are in: four bytes, and the type names the pool | [10](ownership.md#10-implementation-status) |

It cost about 1,850 lines of C++ and 90 error fixtures, against the
"several thousand lines" estimated here for the affine form with
containers. The split that made it cheap is the one
[ownership.md section 2](ownership.md#2-ownership-is-two-features) draws:
an obligation is a fact the checker tracks, a release is code the compiler
writes, and only the second is expensive.

What it leaves open is in
[ownership.md 10.1](ownership.md#101-what-is-left-open), and two of its
three items are this note's business:

* **A handle stored as a pointer is checked as the program runs.** A
  `linear T?` field has no pool in its type, so `release` of a handle read
  out of one compares it against the pool: a subtraction, a remainder and
  a compare. The remedy named there is a pointer with a link's static
  identity, `T& in pool.items`.
* **Locals.** A type cannot name a local pool, so a local pool's stored
  handles are pointers with that check, and its scope exit knows the array
  and not the pool.

Both are one gap, and it is the gap [2.4](#24-what-is-left-at-run-time-measured)
finds behind most of the bounds checks that remain: a type can say that a
value belongs to an array only where that array is a global. The plan
takes it up once, for indices, links and handles together
([section 7, version 3](#73-version-3-designs-that-need-a-note-first)).

The fact the optimizer was to spend, a pool that knows its live set and
can compact, needs the release-as-shrink half and waits with it.

### 5.5 Prior art

The question "how does a language make a resource be released exactly
once" has a long record. What it says, by mechanism:

**Linear types, hand-released.** Austral is the cleanest statement of the
linear discipline without a borrow checker: "a value of a linear type
must be used once and only once"; a linear variable declared outside an
`if` must be consumed in every branch or none; one declared outside a
loop may not be consumed inside it; "You cannot return from a function
while there are any unconsumed linear values"; a record holding a linear
field is linear and is taken apart by destructuring; a non-consuming use
is a `borrow` statement whose reference cannot leave it ([austral-spec]).
Its author reports the checker at "600 lines of OCaml" and the algorithm
at "a page of text", and the cost as "you have to call destructors by
hand" and incompatibility with exceptions ([austral-checker],
[austral-cost]). ATS, Idris 2's multiplicities ("There are 0 uses of
linear name d''") and Cogent are the same discipline in research
languages; Cogent is the one place where leak freedom is a theorem, at the
price of a non-recursive purely functional language with a certifying
compiler ([cogent]). Vale pairs linear ownership with generational
references for the non-owning links and concludes of its own code: "It's
verbose, but it works!" ([vale-linear]).

**Affine types with a compiler-written release.** Swift added
`~Copyable` types to a mature language in two releases: every parameter
of such a type says `borrowing`, `consuming` or `inout`, a `deinit` runs
on the paths that did not consume the value, `consume x` makes a later
use an error, and generics over them came a release later after reviewers
found the repetition tedious ([se-0390], [se-0377], [se-0427]). Mojo
shipped the same hybrid in January 2026: destruction at last use by
default, and "first-class support for explicitly-destroyed types" as an
opt-in whose diagnostic reads "'file' abandoned without being explicitly
destroyed"; its standard containers had to be adapted to hold them
([mojo-0261], [mojo-anytype]). Rust is the cautionary tale of doing this
late: `#[must_use]` is a lint silenced by `let _ =`, the "must move
types" design needs every `match` arm to move the value and a story for
panics ([must-move]), the survey of the design space ends "I posit that
this system is deeply unpleasant" with "the library work" as the largest
burden ([linear-rust]), and the attempts to add a `Leak` or `Forget`
marker trait founder on backward compatibility ([changing-rules]); the
2026 Rust-for-Linux roadmap still lists the exploration ([rfl-2026]).
The lesson for Goose is to decide handle ownership before `i64` handles
are everywhere in user code, and to take the affine default with a
linear opt-in, which is where Swift and Mojo both arrived.

**Scoped bindings with an escape check.** OxCaml's `local_` mode is the
closest "mode on a binding" design: "Stack-allocated values are not
allowed to escape their region", `stack_ e` makes an escape an error
rather than a silent heap fallback, `exclave_` lets a callee return a
fresh local into the caller's region, "Mutable fields and array elements
require their contents to be `global`", a closure capturing a local is
local, and locals may not be passed to tail calls ([oxcaml-local]).
Those are exactly the rules [5.3](#53-scoped-allocations) gets from
Goose's root rules for free, and the two hard ones, no scoped handle in
a mutable container and no capture by an escaping block, are already
errors in Goose. Cyclone's unique pointers are the older relative: affine,
with a swap operator for stores into shared data and garbage collection
as the fallback for an unfreed one ([cyclone-unique]); Pony's `iso`
capability moves out of a field only by destructive read
([pony-destructive]).

**Generations.** Weissflog's handles essay is the industry baseline:
items in per-system arrays, a handle as index plus a tag, a per-slot
generation bumped on release, "otherwise this is a dangling access"
([handles]). Rust's `slotmap` keeps a version per slot and notes the wrap
after 2^31 reuses of one slot as "incredibly unlikely" ([slotmap]); Unity
entities carry an index and a version ([unity-entity]). Vale measured the
cost of checking on every dereference at 10.84% over unchecked code and
less than half the cost of reference counting on its terrain benchmark
([vale-gen]); a Goose pool checks once per lookup, the cheaper profile.
Zig's debug allocator "Never reuses memory addresses" and reports leaks
at `deinit` ([zig-debug-alloc]); Odin's tracking allocator does the same
under `ODIN_DEBUG` ([odin-tracking]). Neither is static, and both cost
nothing to write.

**Machine authors and ownership rules.** There is no study of models
writing Austral or Swift's non-copyable code; the evidence is Rust.
Compiler-guided repair reduced borrowing errors by 75% on CRUST-Bench,
whose authors call them "relatively tractable when explicit compiler
feedback is available" ([crust-bench]); guided repair resolved
borrow-checker violations at 74% across models in SafeTrans
([safetrans]); ownership and lifetime errors were 16.7% of 86,726
failing Rust samples in a 2026 taxonomy ([rust-errors]). The pattern
matches section [3.9](#39-what-the-llm-results-say): a complete, local
rule whose error names the fix ("0 uses of `d`", "`file` abandoned") is
the tractable class, and the cost that hurts a machine author is the one
that hurts a human, virality forcing a container to be taken apart and
rebuilt.

## 6. The cost picture

Gain is what the reviewer learns and what the compiler spends, with the
measurement that sizes it; size is lines of compiler, before fixtures and
spec text, calibrated against features of the same footprint that landed
(`distinct` +202 lines, `extern pure fn` +104, index types +685, `linear`
about 1,850). Items already built are in the last rows, for the record.

| # | Item | The reviewer gains | The compiler spends, measured | Size | Needs |
|---|---|---|---|---|---|
| 1 | A proven condition; an `assert` that loses its check to it ([3.2](#32-contracts-in-the-fact-language-requires-and-ensures)) | nothing yet | 7% of `assert` sites in programs, 29% in the library; the primitive under 8, 9 and 10 | 60 | nothing |
| 2 | The report: `goose check --claims`, JSON, a code lens ([3.6](#36-the-certificate)) | every function's abort set, kept checks with reasons, effects, loops, and the claims it would hold | none; it is how every other row is measured | 550 | nothing |
| 3 | Loop independence, inferred for unmarked loops ([4.1](#41-distinct-roots-as-restrict)) | which loops vectorize, and why the others do not | 1.8-1.9x on the flat stencil under MSVC; nothing lost under clang; 18-22% of the counted loops that store to an element, by a first rule | 400 | nothing |
| 4 | Summaries by field and direction ([4.2](#42-abort-free-loops)) | per parameter: read, written, resized or only grown | bound, from an unsound run: 13% of kept index checks, 17% of kept slice checks, three in four of the re-read lengths | 250 | nothing |
| 5 | `restrict` on `distinct` slices; `pure` on extern prototypes ([4.1](#41-distinct-roots-as-restrict), [3.4](#34-effects-pure-and-frames)) | nothing new | a call or load hoisted under clang: 58x on the constructed case | 120 | nothing |
| 6 | The remaining aborts judged: capacity, `pop_n`, `resize`, a divisor ([3.3](#33-abortfree-no-runtime-check-of-any-kind)) | a complete abort set | three in four `pop_n` and `resize` checks, one in five capacity checks, 4% more divisions; time only under TinyCC | 150 | 1 |
| 7 | The context idiom: a global root and index types, documented, hinted by the report, and tried on `goose_in_goose` ([2.4](#24-what-is-left-at-run-time-measured)) | the remedy, next to each kept check that has it | reaches the class that is 56% of the kept index checks in programs with real work; in `goose_in_goose`, 908 kept checks became 16 | docs, one conversion | 2 |
| 8 | `requires` ([3.2](#32-contracts-in-the-fact-language-requires-and-ensures)) | the precondition in the signature, and at which calls it holds | entry facts in cycles; the check at the calls that prove it, two in three today, placed in the callee or at the calls as the compiler finds cheaper | 350 | 1 |
| 9 | `ensures`, with named results ([3.2](#32-contracts-in-the-fact-language-requires-and-ensures)) | what a result and a length satisfy on return | bound: the 13% of kept index checks indexed by a call's result, and what 4 leaves of its bound | 500 | 8 |
| 10 | `abortfree fn` ([3.3](#33-abortfree-no-runtime-check-of-any-kind)) | "nothing in here can fail", pinned | nothing measurable under an optimizing C compiler; the admission rule of masked lanes and GPU kernels | 300, and the library pass | 6, 8 |
| 11 | `pure fn` as a pin ([3.4](#34-effects-pure-and-frames)) | what the function touches, pinned | nothing in C; compile-time evaluation later | 200 | 2 |
| 12 | Types that name an array that is not a global: indices, links, `T& in pool.items` ([2.4](#24-what-is-left-at-run-time-measured), [5.4](#54-owning-handles-a-free-is-a-shrink)) | stored ids and handles that carry their bound anywhere | the 56% class for programs that cannot use 7, and the release check of a stored `linear` handle | [the note](local_index_types.md): 170 (built), 400 and 250 for three steps that keep the array global; 1,500-2,500 for the types, not advised yet | 7's result |
| 13 | Facts guarded by a boolean ([3.2](#32-contracts-in-the-fact-language-requires-and-ensures)) | "found, and then in range" | unsized | small | 9 |
| 14 | Proven disjointness for marked loops ([4.3](#43-par-for-shared-memory-iteration-proven-race-free)) | nests and strided writes admitted as written | cores and lanes for loops refused today | 1,000 | a refused loop that matters |
| 15 | `terminating`, `decreases` ([3.5](#35-termination)) | "terminates" on loops and arithmetic recursion | nothing | medium | a program that asks |
| 16 | Masked lanes, SIMD types, GPU kernels ([4.4](#44-explicit-simd), [4.5](#45-the-same-bodies-on-a-gpu)) | none | masks, shuffles and gathers where autovectorization stops; 10-100x on map-style kernels | high | masked lanes: under way ahead of everything here, on branch `spmd`; the rest: 10, and experience with `simd for` |
| | *Built:* `par for`, `simd for`, `distinct`, `extern pure fn` ([4.3](#43-par-for-shared-memory-iteration-proven-race-free)) | iterations are independent, checked | cores; lanes: 10.8 → 0.2 ms on one image kernel | on the `rfc-par-for` branch | |
| | *Built:* `linear` handles ([5.4](#54-owning-handles-a-free-is-a-shrink)) | released exactly once | none | about 1,850 | |

Three observations the table makes. The items with measured speed (3, 4,
5) need no syntax and none of the ladder: the proofs they spend are ones
the compiler makes or is handed already. The ladder (8, 9, 10) is worth
building for what the reviewer and the model get from it, and should not
be argued on speed; the October table's "correctness is the path to speed"
holds for 16 only. And the widest reach over the checks that remain is
not on the ladder at all: it is 7 now, and 12 if 7 is not enough.

## 7. Order

Three versions. The first spends what is proven and says it, with no new
syntax, and every item in it is measurable the day it lands. The second
puts claims in signatures. The third is designs that need a note of their
own before any code. Version 1 is built, but for what its items name as
left.

### 7.1 Version 1: spend what is proven, and say it

Built in December 2026, in this order. How each works is in
[implementation.md §5](../implementation.md#5-bounds-check-elimination);
this says what was built, what it measured, and what was left out.

1. **A proven condition, and the `assert` it removes** (item 1): built, for
   conditions of comparisons between terms. One that calls or indexes keeps
   its evaluation.
2. **The report** (item 2): built as `goose check --claims` and
   `--claims-json` ([command_line.md §4](../command_line.md#4-checking-a-program)).
   Over the programs with real work it gives the table of
   [2.4](#24-what-is-left-at-run-time-measured) again: 56% of 3,501 index
   checks proven, 43% of 593 slice checks, and 908 index checks kept in
   `goose_in_goose`, which item 7 has since left with 16. Over 1,164 programs of the corpus, each of the 949
   functions it says would hold `checkfree` compiles with it, and no
   program whose `main` it says cannot abort does, but for two that run out
   of stack and one whose C host breaks the rules of an export. *Left*: the
   code lens, and the variables outside a function that it writes.
3. **Loop independence, inferred** (item 3): built. `blur` under MSVC went
   from 60.8 to 29.0 ms with no annotation, and `blur_rows`,
   `particles_scalar` and `scene` stayed within a percent. 181 of 3,897 loops in the corpus qualify, 84 of
   1,054 in programs with real work. *Left*: stores through an element's
   array, and `__builtin_assume_separate_storage` for clang.
4. **Summaries by field and direction** (item 4): direction only. A callee
   that only grows an array leaves the bounds on its indices standing. With
   an inlined body's references followed to the caller's storage, that
   proved 167 more index and 62 more slice checks over the corpus. *Field
   paths were dropped* on a measurement: a build that wrongly took calls to
   touch no array at all, which bounds what they could give, proved only
   about 100 more index and 140 more slice checks, of 6,400 and 1,900 kept.
   The bound in the table of [section 6](#6-the-cost-picture) came from a
   run that ignored more than calls.
5. **`pure` where C cannot see** (item 5): half built. An `extern pure fn`
   of the program's own has `__attribute__((pure))` on its prototype under
   GCC and clang, and resizes nothing it is handed. *Left*: `restrict` from
   a `distinct` slice, which is what the constructed case of
   [3.4](#34-effects-pure-and-frames) needs.
6. **The remaining aborts** (item 6): built. `pop_n`, `resize`, the capacity
   of a `push`, `append` or `resize`, and a divisor known to be positive.
7. **The context idiom** (item 7): a section in the reference
   ([a context whose ids need no checks](../reference.md#a-context-whose-ids-need-no-checks))
   and a hint in the report, which 1,052 of the 1,545 index checks kept in
   programs with real work get, and 896 of the 908 in `goose_in_goose`.
   That program was then moved to it, whole:

   | `goose_in_goose` | context passed by reference, ids `i64` | global root, index types |
   |---|---:|---:|
   | index checks proven | 339 of 1,247 | 1,077 of 1,093 |
   | conversions into an index type proven | | 190 of 217 |
   | functions that cannot abort | 23 of 152 | 58 of 200 |
   | checks executed, compiling the older sources | 174.2 million | 2.7 million |
   | time for that, built by Goose and MSVC | 224 ms | 189 ms |
   | the same with every index check left out | 195 ms | 183 ms |

   Compiling itself went from 213 to 83 ms, for another reason: that
   compiler specializes a function for each owner its references may have,
   and with no context handed around it makes 506 specializations of its
   own sources where it made 957, and half the C.

   The kept conversions are few in the source and are where what remains
   runs: the parser's token cursor, and the eight functions that take an
   id out of a link the kind of node says is there. What stays a plain
   integer is what is no id of a table (counts, stack slots, labels, and
   offsets into text), the parser's cursor, which moves by `++`, and
   indices into the two arrays that shrink.

   What it cost, which is what an author would meet:

   * *An id that may be absent.* No index type has a "none", and an element
     cannot link to one of its own table before the table has one. Ten
     structs hold a bound type instead, one past the element, with 0 for
     none ([how](index_types.md#111-the-form-written-by-hand)). A
     bare bound type would do but for the implicit conversion of an id to
     it, which is off by one.
   * *Links must be read into a local first.* The analysis follows no
     struct field, so `while e.past > 0 { edges[e.past - 1] }` keeps its
     check and `var p = e.past; while p > 0 { edges[p - 1] }` does not.
   * *One field, one table.* A field that held a symbol, a type or a
     builtin's number by the kind of its node became three, and one list of
     edges shared by nodes, types and fields became one for each.
   * *One compilation per process.* The context cannot be made again, so
     compiling twice in one process, which the fixture did as a test, is
     gone.
   * *`ctx.types[make_type()]`* reads the length before `make_type` adds the
     element, and aborts, whatever the type of the id. The report's hint for
     that check was the type the index already had; it now says to name the
     index first.

   *What this says of item 12*: not urgent for programs. One of 3,300 lines
   could be moved, and nothing in it wanted an array that is not a global's
   but the second compilation. What needs item 12 is libraries, and programs
   with two contexts. Closer at hand was an optional index type,
   `u32 in? ctx.nodes`, for the first point. It is there now
   ([index_types.md §11](index_types.md#11-an-optional-index-type)), which
   also says why facts about a struct's fields, for the second, can wait.

### 7.2 Version 2: claims in the signature

8. **`requires`**, alone and first. *Built, December 2026.* The leading
   `assert`s of the standard library and of `bench/goose` are clauses, and
   the report shows the same checks removed in the bodies. Three stay
   `assert`s: `json`'s, about a `bool` field, and those of `isqrt` and
   `next_pow2`, which `checkfree` code calls with numbers it knows nothing
   of.
9. **`ensures`**, with named results. *Built, December 2026.*
   `samples/22_image_filters.goose` establishes its kernels' preconditions at
   all calls through an `ensures` on `generate`, whose nested loops need an
   `assert` for the product of their lengths. The other half of what it was to
   show did not hold: the allocating functions of `goose_in_goose` cannot say
   `id == ctx.nodes.len - 1`. Their ids are `u32`, a grow-only array can be
   longer than that, and `as` then wraps to another element (spec §3.11).
   What is true for certain, `id < ctx.nodes.len`, is what the type of the id
   says already.
10. **`abortfree fn`**, with the spec's core lists (§7.19). *Built, December
    2026.*
    * *It is checked as the compiler generates C.* Codegen records the places
      where a release build can abort. Some runtime helpers, including those
      for division and `chunk`, still test their arguments when the compiler
      proves those tests cannot fail. Each
      function of the repository that the report says would hold it, or would
      not, was declared so: the two agree but for 12 places where the report
      counts an abort of a callee that the calls made there rule out. Of the
      206 tests that end in an abort, none compiles with it on `main` but those
      that abort in a debug build only, run out of stack, or are called back by
      C, and two that show a known error of the analysis.
    * *What it depends on is whose C it is.* That comparison missed one hole,
      which a review found: a body that the optimizer reduced to a value took
      the claim with it when it was inlined. `bench/bce_fuzz.py` now declares
      the functions it writes `abortfree` and runs those that are accepted.
    * *The proofs came with it*: a division by what is not 0, equal lengths of a
      `move_from`, a pool's `free`, a `chunk`, an `abort` that is not reached.
      Programs without a claim use the same proofs.
    * *The library holds much of it already, and declares nothing.* Of the 555
      functions of it that its tests run, 286 cannot abort, among them `find`,
      `trim`, `parse_int`, `sum`, `filter`, `join` and all of `vec`, `mat` and
      `math`. A claim there would make `goose check` generate C for every
      program, a fifth more time, for what one test holds as well.
    * *Left*: a `push` onto a `T[..]`, whose capacity is a value, is never
      proven, since the analysis has no term for `.cap`. A condition
      `b.len < b.cap` therefore does not help there.
11. **`pure fn`**, if the pin is wanted by then
    ([section 8](#8-open-questions)).

Together about 1,350 lines by the first estimate. `requires` took three to
four times its share of that, and `ensures` twice, so the rest should be read
the same way.

**Checks that can only fail** needed no claim at all. *Built, December 2026.*
The compiler reports a call that must break a `requires` clause. It applies
the same rule to every check the prover judges, including
an index, a slice, a conversion, a division, a limited array's capacity,
`pop`, `pop_n`, `resize` and `assert` (spec §9.3). What was measured before
building it:

* *It has no false alarms in the repository.* Of 1,402 valid programs, 13
  places were refused, each in a test written to abort there.
* *It finds a quarter of the mistakes that abort.* Of 524 one-token mutations
  of the samples (`<` for `<=`, `len` for `len - 1`, a dropped `+ 1`), 174
  abort when run. 41 of those are refused. A `checkfree` pin on each function
  that holds one today refuses 34, and either of the two 66.
* *`abortfree` would add little to that.* Pinned the same way it refuses one
  mutation more than `checkfree` does. What it is for is the reader of a
  signature, and later GPU kernels.
* *What no check finds is wrong output.* 234 of the mutations print something
  else and abort nowhere. Of what was planned, only `ensures` is about those.

**What an edit lost.** *Built, December 2026.* `goose check --claims-since`
compares the report with an earlier one and lists the checks that stay and did
not before, and the functions that may abort and could not
([command_line.md §4](../command_line.md#4-checking-a-program)). It needs no
claim in the source, which is what most programs have. On the same 524
mutations:

* *Half of the mistakes that abort show.* 47 are refused by now, of 172 that
  abort or are refused, and the comparison names a lost check for 44 of the
  other 125.
* *It is quiet otherwise.* Of the 348 that run to the end or loop forever, 16
  lose a check, mostly to a bound off by one that the input did not reach. The
  rest report nothing.
* *What it lists is short*: 6 lines at the median, with the function and the
  line of the mistake.

### 7.3 Version 3: designs that need a note first

12. **Types that name an array that is not a global.** One question for
    three features: an index type, a relative link and a `linear` handle
    stored as a pointer all need to say "into that array" of an array
    that belongs to a parameter's root or to a local. What a design has
    to settle is which instance a value belongs to: by provenance, as a
    reference's root is tracked, which makes such an integer a
    reference-like value for the lifetime rules; or by a root type of
    which one instance is live at a time. Version 1's item 7 says how
    much of the need is left once programs keep their context global:
    what remains is libraries, which cannot name their user's global, and
    programs that want two contexts at once or one after another.
    *The note is written*:
    [local_index_types.md](local_index_types.md). A library that is
    generic over its id types already has them, for two owners at once. What
    it lacked is the proof in a function that is not inlined, a context
    that can be emptied and made again, and one in a worker. The note puts
    those three first and advises against the types themselves until a
    program needs them. The first is built.
13. **Facts guarded by a boolean**, when `ensures` has been used enough to
    show the idiom is wanted.
14. **Proven disjointness** for `simd for` and `par for`, when a loop that
    matters is refused.
15. **`terminating` and `decreases`**, when a program asks for the claim.
16. **SIMD types and GPU kernels**, after experience with `simd for`.
    Masked lanes, the lowering of a `simd for` body to lanes by Goose
    itself, are no longer waiting here: they were built before version 1
    starts and before `rfc-par-for` lands ([4.4](#44-explicit-simd)),
    since the branch's design stood on the answer, which is that the
    keyword is enough. *Built, December 2026:* sums, minima, maxima and
    counts run in those lanes too, where they gain over the C compiler's
    own vectors (`bench/spmd/REDUCTIONS.md`).

### 7.4 Not on the plan

* A generational pool ([5.2](#52-generations-as-a-library)) and scoped
  allocations ([5.3](#53-scoped-allocations)): `linear` covers what they
  were for, except the stale read, which generations answer with a check.
* An affine form of handles, and a release that is a shrink: they are
  [ownership.md](ownership.md#101-what-is-left-open)'s to take up.
* `pure` and `const` attributes on Goose functions in the generated C:
  measured, nothing ([3.4](#34-effects-pure-and-frames)).
* Frames as clauses (`reads`, `writes`): the report shows them.
* Everything [3.7](#37-what-stays-out) keeps out.

## 8. Open questions

Four from the October list are settled elsewhere and gone from this one:
float reductions (a declared `reduce var`,
[child_threads.md 4.6](child_threads.md#46-results-reductions-determinism)),
and the three about owned values in blocks, arrays and relative links
([ownership.md section 10](ownership.md#10-implementation-status)). Two are
settled here: a `requires` on an `export fn` is its entry check
([3.2](#32-contracts-in-the-fact-language-requires-and-ensures)); and
`abortfree` judges the store of a relative reference for the largest stack
reservation, so that it does not hold in one build and fail in another.

* **Names.** `checkfree` slightly overpromises, and `abortfree` says what it
  means. Both are taken.
  Folding the two rungs into one word is answered by the count in
  [3.3](#33-abortfree-no-runtime-check-of-any-kind): a quarter of the
  functions that hold the weaker claim fail the stronger, so there are two.
* **Clause syntax and named results.** `result` is a builtin since
  coroutines (`result(frame)`), so a clause names what the signature
  names: `-> at: i64`, and `-> idx: i64, found: bool` for several. Named
  results are a change to §7.3 with uses beyond clauses (documentation,
  the language server), and they are the larger half of `ensures`. Where
  the clauses stand relative to a `coro fn`'s `yield T resume U` waits
  until clauses on coroutines are wanted.
* **The pin.** Whether `pure fn` on a body should be accepted, which
  lifts an error the `rfc-par-for` branch chose
  ([3.4](#34-effects-pure-and-frames)). And if so, whether there are two
  words: the proposed `pure` may read immutable globals, and a stricter
  one that reads only its arguments is the form a compiler can evaluate.
* **Inferred independence under clang.** Clang's loop pragma is a request
  as well as an assertion, and the inference must not make requests
  ([4.1](#41-distinct-roots-as-restrict)). Whether
  `__builtin_assume_separate_storage` carries the fact without the
  request, on the clang versions Goose supports, is to be measured.
* **Which instance.** The design question of
  [7.3](#73-version-3-designs-that-need-a-note-first): a type that names
  an array of a parameter's root has to say of which root, by a
  provenance the checker tracks on the value or by a root type with one
  live instance. [local_index_types.md](local_index_types.md) prefers a
  third, a path from a variable in scope, and to wait with it.
* **Old values.** `ensures` refuses a clause that names a parameter the body
  may reassign. Whether an `old(x)` is ever worth its
  complexity is for a program to show.
* **The JIT.** A check costs time under TinyCC and none under an
  optimizing compiler ([4.2](#42-abort-free-loops)). How much the
  development loop's speed should weigh in ordering version 1 is a matter
  of what `goose run` is used for.
* **Compile-time evaluation** of `pure` calls through the in-process
  backend: its own note.
* **A `nowrap` rung** for signed arithmetic, and whether release-mode
  wrapping should stay the semantics for `abortfree` code or whether such
  code should be allowed to ask for the debug checks to be proven away
  instead of skipped.

## References

<!-- TODO: spec/implementation anchors and the remaining external links -->

[algoveri]: https://arxiv.org/abs/2602.09464 "AlgoVeri: 77 classical algorithms with aligned specifications in Dafny, Verus and Lean (2026)"
[vericoding]: https://arxiv.org/abs/2509.22908 "Vericoding: Benchmarking LLMs on Formally Verified Code Generation (2025)"
[clever]: https://arxiv.org/abs/2505.13938 "CLEVER: a curated benchmark for formally verified code generation in Lean (2025)"
[dafnybench]: https://arxiv.org/abs/2406.08467 "DafnyBench: a benchmark for formal software verification (2024)"
[verusage]: https://arxiv.org/abs/2512.18436 "VeruSAGE: agents on 849 proof tasks from eight verified Verus systems (2025/2026)"
[verina]: https://arxiv.org/abs/2505.23135 "Verina: benchmarking verifiable code generation (2025)"
[veribench]: https://icml.cc/virtual/2026/82455 "VeriBench: Python to Lean verification tasks (ICML 2026)"
[spec-harness]: https://arxiv.org/abs/2604.00280 "Spec-Harness: 22.7% of verifier-accepted JML specs have no postcondition (2026)"
[nl2contract]: https://arxiv.org/abs/2510.12702 "Beyond Postconditions: generating pre- and postconditions from natural language (2025)"
[alphaverus]: https://arxiv.org/abs/2412.06176 "AlphaVerus: bootstrapping formally verified code generation (2024)"
[prover-judge]: https://arxiv.org/abs/2607.14340 "The Prover Is the Judge: agents discharging 49,280 GNATprove obligations (2026)"
[exverus]: https://arxiv.org/abs/2603.25810 "ExVerus: source-level counterexamples for LLM proof repair in Verus (2026)"
[loris]: https://arxiv.org/abs/2605.17914 "LORIS: localized feedback for LLM loop invariants (TOPLAS 2026)"
[baldur]: https://arxiv.org/abs/2303.04910 "Baldur: whole-proof generation and repair with LLMs (2023)"
[kverus]: https://arxiv.org/abs/2605.03822 "KVerus: Verus proof synthesis across verifier releases (ASE 2026)"
[loopy]: https://arxiv.org/abs/2311.07948 "Loopy: LLM loop invariants checked by Frama-C (2023)"
[autoverus]: https://arxiv.org/abs/2409.13082 "AutoVerus: automated proof generation for Rust code (OOPSLA 2025)"
[type-constrained]: https://arxiv.org/abs/2504.09246 "Type-constrained code generation with language models (2025)"
[multi-lcb]: https://arxiv.org/abs/2606.20517 "Multi-LCB: 24 models across twelve languages (ICLR 2026)"
[rustassistant]: https://arxiv.org/abs/2308.05177 "RustAssistant: fixing Rust compilation errors with LLMs (2023)"
[fstar-synth]: https://arxiv.org/abs/2405.01787 "Towards Neural Synthesis for SMT-Assisted Proof-Oriented Programming (F*, ICSE 2025)"
[anthropic-fv]: https://www.anthropic.com/research/formal-verification "Anthropic and Theorem: formal verification of fuzz entry points in 123 libraries (October 2026)"
[sonar]: https://www.sonarsource.com/company/press-releases/sonar-data-reveals-critical-verification-gap-in-ai-coding/ "Sonar: the verification gap in AI coding (January 2026)"
[trust-calibrated]: https://arxiv.org/abs/2606.01969 "Trust-calibrated code review of agent changes (JetBrains, 2026)"
[kleppmann]: https://martin.kleppmann.com/2025/12/08/ai-formal-verification.html "Kleppmann: AI and formal verification (December 2025)"

[austral-spec]: https://austral-lang.org/spec/spec.html "The Austral specification: linear types"
[austral-checker]: https://borretti.me/article/how-australs-linear-type-checker-works "Borretti: how Austral's linear type checker works"
[austral-cost]: https://blog.lambdaclass.com/austral/ "Borretti: Austral, on LambdaClass (costs of linear types)"
[cogent]: https://trustworthy.systems/projects/OLD/cogent "Cogent: a certifying language for file systems (leak freedom as a theorem)"
[vale-linear]: https://verdagon.dev/blog/linear-types-borrowing "Verdagon: linear types and borrowing in Vale"
[se-0390]: https://github.com/apple/swift-evolution/blob/main/proposals/0390-noncopyable-structs-and-enums.md "Swift SE-0390: noncopyable structs and enums"
[se-0377]: https://github.com/apple/swift-evolution/blob/main/proposals/0377-parameter-ownership-modifiers.md "Swift SE-0377: borrowing and consuming parameter ownership modifiers"
[se-0427]: https://forums.swift.org/t/accepted-se-0427-noncopyable-generics/73560 "Swift SE-0427 accepted: noncopyable generics"
[mojo-0261]: https://mojolang.org/releases/v0.26.1/ "Mojo 0.26.1 release notes: explicitly-destroyed types"
[mojo-anytype]: https://mojolang.org/docs/std/traits/anytype/AnyType/ "Mojo: AnyType, Deinitable and linear types"
[must-move]: https://smallcultfollowing.com/babysteps/blog/2023/03/16/must-move-types/ "Matsakis: must move types (2023)"
[linear-rust]: https://faultlore.com/blah/linear-rust/ "Gankra: the pain of real linear types in Rust"
[changing-rules]: https://without.boats/blog/changing-the-rules-of-rust/ "boats: changing the rules of Rust (Leak)"
[rfl-2026]: https://goals.rust-lang.org/2026/roadmap-rust-for-linux.html "Rust project goals 2026: Rust for Linux roadmap"
[oxcaml-local]: https://oxcaml.org/documentation/stack-allocation/reference/ "OxCaml: stack allocation reference (local_, stack_, exclave_)"
[cyclone-unique]: https://cyclone.thelanguage.org/wiki/Pointers%20with%20Restricted%20Aliasing "Cyclone: pointers with restricted aliasing (unique pointers)"
[pony-destructive]: https://tutorial.ponylang.io/reference-capabilities/consume-and-destructive-read.html "Pony: consume and destructive read"
[handles]: https://floooh.github.io/2018/06/17/handles-vs-pointers.html "Weissflog: handles are the better pointers"
[slotmap]: https://docs.rs/slotmap/latest/slotmap/ "Rust slotmap: versioned slots"
[unity-entity]: https://docs.unity3d.com/Packages/com.unity.entities@1.3/api/Unity.Entities.Entity.html "Unity Entities: Entity index and version"
[vale-gen]: https://verdagon.dev/blog/generational-references "Verdagon: generational references and their measured cost"
[zig-debug-alloc]: https://raw.githubusercontent.com/ziglang/zig/master/lib/std/heap/debug_allocator.zig "Zig std.heap.DebugAllocator: leak reporting"
[odin-tracking]: https://odin-lang.org/docs/overview/ "Odin overview: the tracking allocator"
[crust-bench]: https://arxiv.org/abs/2504.15254 "CRUST-Bench: C to safe Rust transpilation benchmark (2025)"
[safetrans]: https://arxiv.org/abs/2505.10708 "SafeTrans: LLM-assisted translation from C to Rust (2025)"
[rust-errors]: https://arxiv.org/abs/2608.00661 "Unreliable in practice: a taxonomy of 86,726 erroneous LLM Rust samples (2026)"

[zig-simd]: https://raw.githubusercontent.com/ziglang/zig/master/lib/std/simd.zig "Zig std.simd: suggestVectorLength"
[dotnet-simd]: https://learn.microsoft.com/en-us/dotnet/standard/simd "Microsoft: SIMD-accelerated types in .NET (Vector<T>, remainder handling)"
[highway]: https://github.com/google/highway "Google Highway: portable SIMD with runtime dispatch"
[rust-simd-2026]: https://shnatsel.github.io/state-of-simd-rust-2026/ "The state of SIMD in Rust, 2026"
[ispc]: https://ispc.github.io/ispc.html "ISPC user's guide: uniform, varying, foreach"
[openmp-simd]: https://www.openmp.org/spec-html/5.0/openmpsu42.html "OpenMP 5.0: the simd construct"
[ispc-perf]: https://ispc.github.io/perf.html "ISPC performance: measured speedups"
[ispc-retro]: https://pharr.org/matt/blog/2018/04/29/ispc-retrospective.html "Pharr: ISPC retrospective"
[ispc-volta]: https://pharr.org/matt/blog/2018/04/21/ispc-volta-c-and-spmd.html "Pharr: Volta, C and SPMD (mask maintenance)"
[ispc-dev]: https://github.com/ispc/ispc/wiki/ISPC-Development-Guide "ISPC development guide: LLVM dependency"
[gcc-vec]: https://gcc.gnu.org/onlinedocs/gcc/Vector-Extensions.html "GCC: vector extensions"
[clang-ext]: https://clang.llvm.org/docs/LanguageExtensions.html "Clang language extensions: vectors, reductions, masked builtins"
[gcc-clones]: https://gcc.gnu.org/onlinedocs/gcc-14.2.0/gcc/Common-Function-Attributes.html "GCC: target_clones attribute"
[bend]: https://github.com/HigherOrderCO/Bend "Bend: a massively parallel high-level language"
[bend-hn]: https://news.ycombinator.com/item?id=40390287 "Bend launch discussion with benchmark numbers (2024)"
[cuda-restrictions]: https://docs.nvidia.com/cuda/cuda-programming-guide/05-appendices/cpp-language-support.html "CUDA C++ programming guide: C++ language support in device code"
[opencl-restrictions]: https://registry.khronos.org/OpenCL/sdk/3.0/docs/man/html/restrictions.html "OpenCL C 3.0: restrictions"
[sycl-2020]: https://www.khronos.org/blog/sycl-2020-what-do-you-need-to-know "Khronos: SYCL 2020"
[wgsl]: https://www.w3.org/TR/WGSL/ "WebGPU Shading Language specification"
[rust-gpu]: https://github.com/Rust-GPU/rust-gpu "rust-gpu: Rust as a shader language"
[rust-gpu-perf]: https://github.com/Rust-GPU/rust-gpu/discussions/614 "rust-gpu discussion 614: performance against hand-written WGSL"
[cudajl]: https://cuda.juliagpu.org/stable/usage/overview/ "CUDA.jl: overview and kernel restrictions"
[mojo-gpu]: https://max.modular.com/stable/gpu/fundamentals "Mojo GPU programming fundamentals"
[chapel-gpu]: https://chapel-lang.org/docs/technotes/gpu.html "Chapel: GPU programming technote"
[taichi-kernels]: https://docs.taichi-lang.org/docs/kernel_function "Taichi: kernels and functions"
[taichi-debug]: https://docs.taichi-lang.org/docs/debugging "Taichi: debugging (assert and print per backend)"
[numba-cuda]: https://numba.readthedocs.io/en/stable/cuda/cudapysupported.html "Numba: supported Python features in CUDA kernels"
[vulkan-features]: https://docs.vulkan.org/refpages/latest/refpages/source/VkPhysicalDeviceVulkan12Features.html "Vulkan 1.2 features: 64-bit atomics"
[nvidia-int64]: https://forums.developer.nvidia.com/t/question-about-64-bit-integer-performance/64147 "NVIDIA forums: 64-bit integer performance"
[futhark-0181]: https://futhark-lang.org/blog/2020-10-08-futhark-0.18.1-released.html "Futhark 0.18.1: 64-bit sizes and their cost"
[vulkan-robust]: https://docs.vulkan.org/spec/latest/chapters/shaders.html "Vulkan specification: robust buffer access"
[robustness2]: https://docs.vulkan.org/refpages/latest/refpages/source/VK_EXT_robustness2.html "VK_EXT_robustness2"
[compute-sanitizer]: https://docs.nvidia.com/compute-sanitizer/ComputeSanitizer/index.html "NVIDIA Compute Sanitizer"
[metal-wwdc]: https://developer.apple.com/videos/play/wwdc2020/10616/ "WWDC20: debug GPU-side errors in Metal"
[naga-bounds]: https://docs.rs/naga/latest/naga/proc/index/enum.BoundsCheckPolicy.html "naga: BoundsCheckPolicy"
[futhark-bounds]: https://futhark-lang.org/blog/2020-07-13-bounds-checking.html "Futhark: bounds checking on GPUs"
[dex]: https://arxiv.org/abs/2104.05372 "Dex: getting to the point, index sets as types"
[futhark]: https://futhark-lang.org/ "Futhark"
[sdl-shadercross]: https://github.com/libsdl-org/SDL_shadercross "SDL_shadercross"
[sdl-compute]: https://wiki.libsdl.org/SDL3/SDL_CreateGPUComputePipeline "SDL3: SDL_CreateGPUComputePipeline (binding model)"
[triton]: https://triton-lang.org/main/getting-started/tutorials/03-matrix-multiplication.html "Triton tutorial: matrix multiplication against cuBLAS"

[wuffs]: https://github.com/google/wuffs "Wuffs: Wrangling Untrusted File Formats Safely"
[wuffs-facts]: https://github.com/google/wuffs/blob/main/doc/note/facts.md "Wuffs: facts"
[wuffs-assert]: https://github.com/google/wuffs/blob/main/doc/note/assertions.md "Wuffs: assertions"
[wuffs-bounds]: https://github.com/google/wuffs/blob/main/doc/note/bounds-checking.md "Wuffs: bounds checking"
[wuffs-png]: https://nigeltao.github.io/blog/2021/fastest-safest-png-decoder.html "Tao: the fastest, safest PNG decoder in the world"
[no-panic]: https://docs.rs/no-panic "Rust no_panic crate"
[rust-no-panic-2015]: https://internals.rust-lang.org/t/no-panic/1356 "Rust internals: #[no_panic] (2015)"
[rust-no-panic-2025]: https://internals.rust-lang.org/t/what-is-the-status-on-the-panic-free-subset-of-rust-idea/22155 "Rust internals: status of a panic-free subset (2025)"
[rust-immediate-abort]: https://github.com/rust-lang/rust/issues/118393 "Rust: panic=immediate-abort"
[ada-restrictions]: https://docs.adacore.com/gnat_rm-docs/html/gnat_rm/gnat_rm/standard_and_implementation_defined_restrictions.html "GNAT reference manual: restrictions"
[frama-c-rte]: https://frama-c.com/fc-plugins/rte.html "Frama-C: the RTE plugin"
[nim-effects]: https://nim-lang.org/docs/manual.html "Nim manual: effect system"
[koka]: https://ar5iv.labs.arxiv.org/html/1406.2061 "Leijen: Koka, programming with row-polymorphic effect types"
[flix]: https://flix.dev/ "The Flix programming language"
[d-pure]: https://dlang.org/spec/function.html "D language specification: functions (pure, nothrow, @nogc)"
[d-inference]: https://www.digitalmars.com/d/archives/digitalmars/D/Avoid_attribute_soup_by_doing_attribute-infering_for_function_s_of_377370.html "D forum: attribute soup and attribute inference"
[fortran-pure]: https://j3-fortran.org/doc/year/18/18-007r1.pdf "Fortran 2018 draft standard: pure procedures (clause 15.7)"
[rust-const-fn]: https://doc.rust-lang.org/reference/const_eval.html "Rust reference: constant evaluation"
[gcc-attrs]: https://gcc.gnu.org/onlinedocs/gcc/Common-Attributes.html "GCC: common function attributes (pure, const)"
[ocaml-effects]: https://ocaml.org/manual/effects.html "OCaml manual: effect handlers"
[dafny-reads]: https://github.com/dafny-lang/dafny/pull/4440 "Dafny PR 4440: reads clauses on methods"
[spark-gg]: https://docs.adacore.com/spark2014-docs/html/ug/en/source/how_to_write_subprogram_contracts.html "SPARK user's guide: generation of dependency contracts"
[prusti]: https://www.pm.inf.ethz.ch/research/prusti.html "Prusti: verification of Rust programs"
[idris-total]: https://idris2.readthedocs.io/en/latest/tutorial/theorems.html "Idris 2: totality checking"
[agda-termination]: https://agda.readthedocs.io/en/latest/language/termination-checking.html "Agda: termination checking"
[lean-termination]: https://lean-lang.org/doc/reference/latest/Definitions/Recursive-Definitions/ "Lean 4 reference: recursive definitions and termination"
[dafny-termination]: https://dafny.org/dafny/OnlineTutorial/Termination "Dafny tutorial: termination"
[spark-variants]: https://docs.adacore.com/spark2014-docs/html/ug/en/source/assertion_pragmas.html "SPARK user's guide: loop variants"
[acl2-defun]: https://www.cs.utexas.edu/~moore/acl2/v6-3/DEFUN.html "ACL2: defun and measures"
[loop-patterns]: https://eceasst.org/index.php/eceasst/article/view/2191 "Pani, Veith, Zuleger: Loop patterns in C programs (2015)"
[loopus]: https://arxiv.org/abs/1203.5303 "Zuleger et al.: bound analysis of imperative programs with the size-change abstraction (Loopus)"
[stackanalyzer]: https://www.absint.com/stackanalyzer/index.htm "AbsInt StackAnalyzer"
[gnatstack]: https://www.adacore.com/press/adacore-announces-innovative-stack-analysis-tool "AdaCore: GNATstack"
[cargo-call-stack]: https://github.com/japaric/cargo-call-stack "cargo-call-stack"
[zig-stack]: https://github.com/ziglang/zig/issues/1639 "Zig issue 1639: eliminate stack overflow"
[sel4-faq]: https://sel4.systems/About/FAQ.html "seL4 FAQ: no heap"
[misra-21-3]: https://www.mathworks.com/help/bugfinder/ref/misrac2012rule21.3.html "MISRA C:2012 rule 21.3"
[jasmin-ct]: https://jasmin-lang.readthedocs.io/en/stable/tools/ct.html "Jasmin: constant-time checking"
[subtle]: https://docs.rs/subtle "Rust subtle crate"

[spark-avocs]: https://www.adacore.com/uploads/papers/spark_avocs_2018.pdf "Dross et al.: Climbing the software assurance ladder (AVoCS 2018)"
[spark-guidance]: https://www.adacore.com/uploads/books/Spark-Guidance-1.2-web.pdf "AdaCore and Thales: Implementation Guidance for the Adoption of SPARK, release 1.2"
[spark-hcss]: https://www.sos-vo.org/system/files/sos_files/Levels_of_Software_Assurance_in_SPARK.pdf "Moy: Levels of software assurance in SPARK (HCSS 2017)"
[spark-usage]: https://docs.adacore.com/spark2014-docs/html/ug/en/usage_scenarios.html "SPARK user's guide: applying SPARK in practice"
[spark-nvidia]: https://www.adacore.com/blog/nvidia-security-team-what-if-we-just-stopped-using-c "AdaCore: NVIDIA security team, what if we just stopped using C"
[spark-keynote]: https://proteancode.com/keynote.pdf "Chapman and Schanda: Are we there yet? Twenty years of industrial theorem proving with SPARK (ITP 2014)"
[spark-ai]: https://www.adacore.com/blog/foundational-cryptography-in-spark "AdaCore: foundational cryptography in SPARK, written with AI (2026)"
[dafny-guide]: https://dafny.org/dafny/OnlineTutorial/guide "Dafny: getting started guide"
[dafny-brittle]: https://dafny.org/blog/2023/12/01/avoiding-verification-brittleness/ "Dafny blog: avoiding verification brittleness"
[ironfleet]: https://6826.csail.mit.edu/2019/papers/ironfleet.pdf "Hawblitzel et al.: IronFleet (SOSP 2015)"
[verus-sosp]: https://par.nsf.gov/servlets/purl/10630619 "Lattuada et al.: Verus, a practical foundation for systems verification (SOSP 2024)"
[sel4-whitepaper]: https://sel4.systems/About/seL4-whitepaper.pdf "The seL4 whitepaper"
[mariposa]: https://www.microsoft.com/en-us/research/publication/mariposa-measuring-smt-instability-in-automated-program-verification/ "Zhou et al.: Mariposa, measuring SMT instability in automated program verification"
[creusot]: https://github.com/creusot-rs/creusot "Creusot: deductive verification of Rust"
[aeneas]: https://github.com/AeneasVerif/aeneas "Aeneas: verification of Rust by functional translation"
[frama-c-wp]: https://frama-c.com/fc-plugins/wp.html "Frama-C: the WP plugin"
[why3]: https://www.why3.org/ "Why3"
[flux]: https://arxiv.org/abs/2207.04034v2 "Lehmann et al.: Flux, liquid types for Rust"
[liquid-rw]: https://ranjitjhala.github.io/static/real_world_liquid.pdf "Vazou et al.: LiquidHaskell, experience with refinement types in the real world (Haskell 2014)"
[liquid-termination]: https://ranjitjhala.github.io/static/refinement_types_for_haskell.pdf "Vazou et al.: Refinement types for Haskell (ICFP 2014)"
[whiley]: https://whileydave.com/publications/PG13_FTSCS_preprint.pdf "Pearce and Groves: Whiley, a platform for research in software verification"
[lean-about]: https://lean-lang.org/about/ "About Lean"
[lean-beans]: https://arxiv.org/abs/1908.05647 "Ullrich and de Moura: Counting immutable beans"
[lean-omega]: https://leanprover-community.github.io/mathlib4_docs/Lean/Elab/Tactic/Omega.html "Lean: the omega tactic"
[sampcert]: https://arxiv.org/html/2412.01671v3 "SampCert: verified differential-privacy samplers in Lean, deployed at AWS"
[kani]: https://arxiv.org/html/2607.01504 "Kani: a model checker for Rust (2026)"
[kani-std]: https://arxiv.org/html/2606.17374 "Verifying the Rust standard library with Kani (2026)"
[cbmc]: https://arxiv.org/abs/2302.02384 "Kroening et al.: CBMC, the C bounded model checker"
[astree]: https://www.astree.ens.fr/ "Astrée"
[astree-erts]: https://cs.nyu.edu/~pmc309/publications.www/KastnerEtAl-ERTS2-May-2010.pdf "Kästner et al.: Astrée, proving the absence of runtime errors (ERTS 2010)"
[infer]: https://6826.csail.mit.edu/2020/papers/facebook-infer-cacm.pdf "Distefano et al.: Scaling static analyses at Facebook (CACM 2019)"
