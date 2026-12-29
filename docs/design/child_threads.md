# Child threads: fork-join over shared memory inside one program, and how it meets `par for`

<details>
<summary>Table of contents</summary>

- [0. Summary](#0-summary)
- [1. The problem](#1-the-problem)
  - [1.1 What share-nothing costs on a kernel](#11-what-share-nothing-costs-on-a-kernel)
  - [1.2 What "cheap" has to mean](#12-what-cheap-has-to-mean)
- [2. What Goose already decides](#2-what-goose-already-decides)
  - [2.1 A dormant parent freezes every lifetime](#21-a-dormant-parent-freezes-every-lifetime)
  - [2.2 Writability is inferred, so "captured as `const`" is one rule](#22-writability-is-inferred-so-captured-as-const-is-one-rule)
  - [2.3 Bodies are already outlined, and free variables already pass by pointer](#23-bodies-are-already-outlined-and-free-variables-already-pass-by-pointer)
  - [2.4 Two body shapes the stack model allows](#24-two-body-shapes-the-stack-model-allows)
  - [2.5 Program instances, and what a pool thread must adopt](#25-program-instances-and-what-a-pool-thread-must-adopt)
  - [2.6 Backends without threads run the loop](#26-backends-without-threads-run-the-loop)
  - [2.7 What the checker knows about effects today](#27-what-the-checker-knows-about-effects-today)
- [3. What others built](#3-what-others-built)
  - [3.1 Thread level and lane level, side by side](#31-thread-level-and-lane-level-side-by-side)
  - [3.2 The safety rule: who may write what](#32-the-safety-rule-who-may-write-what)
  - [3.3 Pools](#33-pools)
  - [3.4 Reductions](#34-reductions)
  - [3.5 What to take](#35-what-to-take)
- [4. The design](#4-the-design)
  - [4.1 One construct, two levels](#41-one-construct-two-levels)
  - [4.2 Which level a loop gets](#42-which-level-a-loop-gets)
  - [4.3 What a body may touch](#43-what-a-body-may-touch)
  - [4.4 Disjoint writes: structural first, proven second](#44-disjoint-writes-structural-first-proven-second)
  - [4.5 Stackless and stackful bodies](#45-stackless-and-stackful-bodies)
  - [4.6 Results, reductions, determinism](#46-results-reductions-determinism)
  - [4.7 Aborts](#47-aborts)
  - [4.8 In the spec](#48-in-the-spec)
  - [4.9 The runtime](#49-the-runtime)
  - [4.10 What the compiler needs](#410-what-the-compiler-needs)
  - [4.11 The lane lowering: a body compiled to lanes and masks](#411-the-lane-lowering-a-body-compiled-to-lanes-and-masks)
  - [4.12 The lane layer and instruction sets](#412-the-lane-layer-and-instruction-sets)
  - [4.13 Measured: a lowered body against ISPC](#413-measured-a-lowered-body-against-ispc)
  - [4.14 What the fuzzer found in the C compilers](#414-what-the-fuzzer-found-in-the-c-compilers)
  - [4.15 Sixty-four-bit integers in lanes](#415-sixty-four-bit-integers-in-lanes)
- [5. The query engine's phases, written out](#5-the-query-engines-phases-written-out)
- [6. Options side by side](#6-options-side-by-side)
- [7. Recommendation and order](#7-recommendation-and-order)
  - [7.1 The lane lowering in stages](#71-the-lane-lowering-in-stages)
- [8. Open questions](#8-open-questions)
- [References](#references)

</details>

Research note, November 2026. Nothing here is implemented, and every piece
of syntax is a placeholder. The question, from
[goose#234](https://github.com/aardappel/goose/issues/234), is how a Goose
program can split work over a large array across cores *without copying
the array*: threads that read the parent's data in place and each write a
disjoint part of an output, started and joined cheaply enough to be used
once per pass of a query engine or an image pipeline. The second question is
how such threads combine with the SIMD-level `par for` proposed in
[llm_frontier.md §4.3](llm_frontier.md#43-par-for-shared-memory-iteration-proven-race-free):
an outer split over pooled threads and an inner split over lanes, in one
language. Section 1 is the problem with measurements, section 2 what the
language already settles, section 3 the prior art, section 4 the design,
section 6 the alternatives, section 7 the order to build in.

**Status (branch `rfc-par-for`, November 2026).** Steps 1 to 4 of [section
7](#7-recommendation-and-order) are implemented as an experiment: the
chunking builtins, the effect summary (`FnSpec::effects`,
`FnSpec::outerwrites`), `par for` with structural ownership, integer
reductions, the pool, `GOOSE_THREADS`, the sequential fallback under TinyCC,
and `simd for` as the vectorizer's independence assertion (spec §11.3,
reference §22, implementation.md §6.16). Two rules the note did not state
were needed for soundness and are in the checker: a captured array the
iterations write may be read in the body only at the loop variable's index,
and so may any captured array that may be the same storage, where two
parameters are known apart only by a `distinct` qualifier on one of them,
checked at every call (spec §7.1; an inference from the exactness of their
roots was tried first and dropped, since it failed late, in codegen, at the
loop rather than at the call that passed one array twice). A `simd for` body
is inlined whole, every call in it whatever its size, and a callee no
inliner removes is rejected there, so the C compiler always sees one loop.
A float `reduce var` is a reduction in a fixed shape of blocks and lanes
(spec §11.3), the same bits under every chunk count and from every loop
kind; `min` and `max` reductions are the shape `x = min(x, e)` with `std`'s
two-argument `min` and `max`, the variable first, an integer unmarked and a
float as a `reduce var`. Ownership is of one array's own storage (spec
§11.3, from a reader's four counterexamples): an array is owned one way,
its chunks within one partition of an invariant count or bounds, two
arrays owned at the index must be two storages (two views of one array are
refused, two parameters need `distinct`), and ownership stops at a
reference or slice stored in the owned place. Child programs, the proven
rule, the SPMD lowering and an argmin are not
implemented;
`print` in a body stays excluded. Measured on the branch: a warm fork costs
3-5 µs; a pool of every logical CPU made a tiny loop's fork cost a
millisecond (a preempted chunk holds the join), so the default pool leaves
CPUs idle; the `simd for` assertion alone took the blur of `samples/22` from
10.8 ms to 0.2 ms, where the threads could add nothing. The rule for users
that follows, stated in spec §11.3, reference §22 and the tutorial: `par` is
for a loop with milliseconds of work behind each fork and never for a small
one, which `simd` serves at no cost. On the question this note left
implicit, how `simd for` and `simd fn` go together: `simd fn` picks the
instruction sets a function's body is compiled for (versions per level, one
dispatch per call), and a `simd for` gives the function it is in the same
versions without being asked ([4.12](#412-the-lane-layer-and-instruction-sets)): whoever writes `simd for` wants that
loop fast, and at SSE2 the lanes pay least. `simd fn` remains for a
function without one, whose plain loop the C compiler vectorizes and which
wants wider registers for it.

**Status (branch `spmd`, December 2026).** One question was put ahead of
landing `rfc-par-for`, because the branch's design leans on its answer: can `simd for` be ISPC's model in full, a body written per element
with whatever control flow it needs and compiled to lanes and masks by
Goose itself, or must the lane level be vector types that the programmer
writes? The keyword's meaning, "these iterations may run on lanes", is the
right design only if the compiler can make lanes of a body with an `if`
and a `while` in it. The assertion lowering cannot: it hands the C compiler
a fact, and no C compiler vectorizes an outer loop around a
data-dependent inner one. On a Mandelbrot row the pragma changes nothing
under MSVC or clang at SSE2, AVX2 or AVX-512 (0.95-1.03x). The same body
lowered by hand, the way [4.11](#411-the-lane-lowering-a-body-compiled-to-lanes-and-masks)
has the compiler do it and with no cleverness, runs 4.3x faster under MSVC
with AVX2, and under clang 1.9x, 3.5x and 6.6x at SSE2, AVX2 and AVX-512,
against 1.5x, 4.1x and 6.3x for ISPC's own code for the kernel, every
result the scalar loop's bit for bit
([4.13](#413-measured-a-lowered-body-against-ispc)). So the lowering is
worth having, and the C compilers make good code of what Goose would hand
them. Stage 1 of [7.1](#71-the-lane-lowering-in-stages) then had the
compiler do by rule what was done there by hand: an emitter of 1,900
lines over a lane layer of 400 takes Mandelbrot from Goose source to
ISPC's speed (1.8x, 4.3x and 7.1x at the three levels, against ISPC's
1.7x, 4.3x and 6.9x) and a per-element kernel of short branches to 1.4 to
1.9 times ISPC's, and some 3,000 generated loops of nested `if`, `while`,
`break` and `continue` leave the scalar loop's bits at every level. Stage
2 took the rest of what kernels are made of, struct values, arrays of
structs, gathers and `sqrt`'s kind, and a stage after it the cost of
Goose's 64-bit integers, which the lanes now hold in 32 bits wherever a
range proves, or a test at the loop's entry shows, that they fit
([4.15](#415-sixty-four-bit-integers-in-lanes)). Eleven kernels, six of them ISPC's own examples, are lowered as
a Goose programmer writes them, by an emitter of 3,900 lines, each leaving
the scalar loop's bits and ISPC's. Under clang at AVX2 they run at ISPC's
speed or better on seven of the ten that have an ISPC version, and at 1.5
to 1.9 times its speed on the ones with short branches or arrays of
structs ([4.13](#413-measured-a-lowered-body-against-ispc)). The lane layer exists twice, in vector extensions for
clang and in generated intrinsics for MSVC and gcc ([4.12](#412-the-lane-layer-and-instruction-sets)). So the answer
to the question is yes: `simd for` can be ISPC's model in full, with no
qualifier and no vector type in the language. What is left is MSVC's code
for a few of the layer's operations
([7.1](#71-the-lane-lowering-in-stages)).

Three findings bear on the assertion lowering that exists. clang has no
pragma that only asserts independence: `vectorize(assume_safety)` also
overrides the cost model, and slowed an array-of-structs particle update
by 21-28% where it was applied unasked. MSVC's `ivdep`, which does only
assert, took a flat blur from 73 to 37 ms
([llm_frontier.md 4.1](llm_frontier.md#41-distinct-roots-as-restrict)).
And clang's vectorizer miscompiles a loop shape that the pragma hands it,
which a lowered loop does not go through. The differential fuzzer built
for the lowering found that, and three faults of MSVC 19.51's optimizer
besides, one of them in plain scalar code ([4.14](#414-what-the-fuzzer-found-in-the-c-compilers)).

## 0. Summary

* **One claim, two keywords, two levels.** A loop marked `simd for`,
  `par for` or `par simd for` makes one claim, "these iterations are
  independent", checked by one set of rules; the keywords say which
  lowering it gets. `simd` puts iterations on *SIMD lanes* of the calling
  thread and never forks; `par` cuts the range into contiguous chunks on
  *child threads* of the same program and leaves each chunk a plain loop;
  `par simd` does both, chunks on threads and lanes within each chunk,
  which is OpenMP's `parallel for simd`. A `simd for` written inside a
  `par for` body is the other way to get both: ISPC's `launch` plus
  `foreach`, Mojo's `parallelize` plus `vectorize`, Halide's
  `.parallel(y).vectorize(x)`
  ([3.1](#31-thread-level-and-lane-level-side-by-side)). Each level is
  useful alone, and neither has a meaning of its own: the program computes
  what the sequential loop computes
  ([4.1](#41-one-construct-two-levels), [4.2](#42-which-level-a-loop-gets)).
* **The parent is dormant, so sharing is safe.** While the loop runs, no
  code of the parent runs, nothing it owns can grow, shrink or go out of
  scope, and every reference it holds stays valid: Rust's
  `std::thread::scope` argument, which every language that lets children
  borrow a parent's stack makes the same way
  ([2.1](#21-a-dormant-parent-freezes-every-lifetime),
  [3.2](#32-the-safety-rule-who-may-write-what)). The only question left is
  which writes may collide, and the answer is a short list: everything a
  body captures is read-only, except an element it was handed by `for &x`,
  a chunk it was handed by a chunking builtin, and a place the prover shows
  no other iteration touches ([4.3](#43-what-a-body-may-touch),
  [4.4](#44-disjoint-writes-structural-first-proven-second)). Structural
  disjointness needs no new analysis and covers every phase in the issue;
  the two-iteration proof of llm_frontier §4.3 comes second.
* **Two body shapes.** A body with only fixed-size locals runs on a pool
  thread's native stack, with nothing reserved, and may also run on lanes.
  A body with growable locals is compiled as a *child program* with a stack
  block of its own, which the pool thread keeps across forks and rewinds
  between tasks; it runs on threads only, and the chunk the parent's own
  thread runs uses the parent's stacks above its watermarks
  ([4.5](#45-stackless-and-stackful-bodies)).
* **Cheap, measured.** On the 32-thread development machine, today's
  `thread_spawn` plus `thread_wait` costs about 40 µs per worker and 7-10 µs
  per data stack region, all of it the operating system's; a pool of parked
  threads forks and joins 8 children in 9-16 µs and 32 in 43-57 µs, and a
  pool that spins briefly before parking in 0.6-2.8 µs. The copies in and
  out, which the issue measured at 2.5x the single-core time, go away
  entirely ([1.1](#11-what-share-nothing-costs-on-a-kernel),
  [4.9](#49-the-runtime)).
* **What changes against llm_frontier §4.3.** Aborts are allowed at the
  thread level (the program aborts as it would from main's thread; which of
  several possible aborts is reported is unspecified), growable locals are
  allowed through child programs, structural disjointness joins the proven
  kind, and the runtime's pool is shared by both levels
  ([4.7](#47-aborts)).
* **Lanes are the compiler's to make.** `simd for` has two lowerings. The
  first, built, tells the C compiler that the iterations are independent
  and leaves the vectorizing to it, which works for straight-line bodies
  and does nothing for a body with a data-dependent loop or exit in it.
  The second has Goose make the lanes itself: every value that differs
  between iterations becomes a vector, every branch on one a mask, as ISPC
  does, with nothing added to the language since the rules a body already
  meets are that transformation's preconditions. By hand it is worth
  3.5-6.6x on a kernel the first lowering leaves alone, level with ISPC
  ([4.11](#411-the-lane-lowering-a-body-compiled-to-lanes-and-masks),
  [4.13](#413-measured-a-lowered-body-against-ispc)).
* **Order.** Structural chunks and stackless children first, which needs no
  prover work and only a small checker rule, and `simd for` as a vectorizer
  assertion: both built. Then the lane lowering, ahead of everything else
  because the keyword's design stands on it
  ([7.1](#71-the-lane-lowering-in-stages)); then child programs and the
  two-iteration proof ([7](#7-recommendation-and-order)).

## 1. The problem

### 1.1 What share-nothing costs on a kernel

Goose's threads share nothing: a worker is a separate program with its own
data stacks and its own copies of the globals it uses, fed by typed queues
of flat values ([spec §11.2](../goose_spec.md#112-concurrency)). That is
why the language has no locks and no data races, and it is the right shape
for servers and pipelines. For a kernel over one large array it is the
wrong shape, because the data is already in place and the work is a loop
whose iterations are independent. The issue's measurements, 8 cores at
`-O2`:

| Workload | 1 core | 8 workers through queues | 8 pooled workers in place |
|---|---|---|---|
| `samples/22_image_filters.goose` at 3840x2160, 20 blur passes and Sobel | 78 ms | 38 ms | 10 ms |
| 128 MB `i64` transform with an 8 MB lookup table, 20 passes | 151 ms | 418 ms | 50 ms |

The queue version is slower than one core on the second workload because
the main thread slices and copies 128 MB into `qput` messages and copies
the results back out of `qget` messages, alone, twenty times, and the 8 MB
table goes to each worker as a copy. The third column is the issue
author's prototype of what this note proposes: workers that read `const
T[:]` views of the parent's arrays and write disjoint `T[:]` runs of the
output, with their data stacks kept across passes.

Spawning is the second cost, and it is worth knowing its size before
designing a pool. Measured here on the 32-thread development machine
(Windows, clang), with `bench/fork_cost/spawn_cost.goose` and
`bench/fork_cost/pool_cost.c`:

| Children | `thread_spawn` + `thread_wait`, empty worker | the same, worker with two data stacks | `CreateThread` + join, C | pool, parked, fork + join | pool, spinning, fork + join |
|---|---|---|---|---|---|
| 8 | 327 µs | 451 µs | 338-346 µs | 8.5-15.5 µs | 0.6-0.7 µs |
| 16 | 637 µs | 865 µs | 624-651 µs | 21-23 µs | 1.2-1.4 µs |
| 31 or 32 | 1238 µs | 1637 µs | 1214-1256 µs | 43-57 µs | 2.3-2.8 µs, once 39 µs |

So today's spawn is the operating system's thread creation, about 40 µs
per worker, plus 7-10 µs for each 2 GB region a worker's data stacks
reserve, commit a page of, and release; Goose's own packing and unpacking
is noise beside that. A persistent pool woken through `WaitOnAddress`
(Linux: a futex) is 25-40x cheaper, and a pool whose workers spin for a
bounded time before parking, which is what every production runtime does
([3.3](#33-pools)), is 200-500x cheaper. The one slow spinning round at
32 children is the oversubscription hazard: with every logical CPU busy
spinning, a worker that the scheduler preempts delays the join, which is
why libgomp spins only 1000 times when there are more threads than CPUs.

Against the issue's numbers: a pass of the 128 MB transform takes 2.5 ms
pooled, so spawning eight stack-owning workers per pass (0.45 ms) would be
18% of it, and a parked pool's fork (10 µs) 0.4%. A query engine's phases
over partitions of a few megabytes are shorter than that, and there the
spawn would exceed the work.

### 1.2 What "cheap" has to mean

Four costs, in the order they matter:

1. **No copies of inputs.** The children read the parent's arrays where
   they are. This is the whole 418 ms.
2. **No copies of outputs.** Each child writes its part of the output
   where the parent will read it. Per-child growable results, where a
   program needs them, are the one place a copy is tolerable, and it is
   one copy of the result rather than two of everything
   ([4.6](#46-results-reductions-determinism)).
3. **No operating system thread per pass.** A pool, started lazily, kept
   for the program's life.
4. **No data stack regions per pass.** A child that owns no growable local
   needs no regions at all; one that does keeps its block across passes
   and rewinds it ([4.5](#45-stackless-and-stackful-bodies)).

And one cost the issue did not name, which the share-nothing design pays
on every spawn: a worker's globals are copied at `thread_spawn`
([implementation.md §6.8](../implementation.md#68-threads-and-queues)). A
child reads the parent's globals in place and copies none.

## 2. What Goose already decides

### 2.1 A dormant parent freezes every lifetime

The safety of a child reading the parent's memory rests on one fact: no
code of the parent runs while the children do. The loop is a statement of
the parent; the parent's thread is inside it until every iteration has
ended. So nothing the parent owns is assigned, grown, shrunk or released
in the meantime, and every reference and slice the body captures is as
valid at the end of the loop as at its start. Goose adds two things that
most languages do not have:

* **Addresses are stable.** Growth "never moves memory; references into a
  data stack are stable for the life of the data beneath them"
  ([spec §1.2](../goose_spec.md#12-memory-model)). A child holding a
  slice of a parent's growable array holds raw addresses that cannot
  change, whatever the parent's array is (it cannot grow anyway, by the
  point above).
* **The outlives rule is already checked.** The body is a block of the
  parent, so a reference made inside it dies inside it, by the same rules
  as any block ([spec §9.1](../goose_spec.md#91-the-outlives-rule),
  [§9.2](../goose_spec.md#92-roots-and-the-depth-check)). Nothing a child
  makes can escape to the parent except through a write to a captured
  place, which [4.3](#43-what-a-body-may-touch) governs.

This is exactly the argument Rust's `std::thread::scope` makes: "scoped
threads can borrow non-`'static` data, as the scope guarantees all threads
will be joined at the end of the scope" ([rust-scope]). Rust learned the
hard way that the guarantee has to be the construct itself and not a
droppable guard (the 2015 "leakpocalypse", [rust-24292], [rfc-1066]), and
every later design (Swift's task groups, Java's structured task scopes
([jep-453]), Kotlin's `coroutineScope` ([kotlin-scope]), Trio's nurseries
("the nursery block doesn't exit until all the tasks inside it have
exited", [njs]), X10's `finish`, Chapel's `forall`) blocks the parent in a
lexical scope for the same reason
([3.2](#32-the-safety-rule-who-may-write-what)). Goose has no destructors
and no way to leak, so the loop statement is that scope and there is
nothing to add.

### 2.2 Writability is inferred, so "captured as `const`" is one rule

Whether a reference or slice may be written through is "inferred per
instantiation, in the same way as roots, with no annotation needed"
([spec §9.5](../goose_spec.md#95-writability)), and the language already
has bindings that are read-only views of writable data: a by-value `for`
binding, a `match` binding, a field of a `const` value. The rule a child
needs, "every variable of the parent is read-only inside the body except
what the loop handed this iteration", is a view of that kind at the
loop's boundary, and the diagnostics exist ("cannot write through a
read-only slice"). Checker analysis 14 in
[analysis_inventory.md](analysis_inventory.md#3-inventory) is 60 lines and
rated A-.

### 2.3 Bodies are already outlined, and free variables already pass by pointer

A child body has to become a C function over a range plus an environment,
which three existing mechanisms give:

* A nested function or function value already receives "the free
  variables of a nested function or function value (fixed ones by pointer,
  resizables as header pointer plus stack, pools as `gs_pref`)"
  ([implementation.md §6.4](../implementation.md#64-the-calling-convention-c3)).
  An outlined body is a nested function whose free variables are packed
  into one struct, with the loop's chunk bounds beside them.
* The thread thunk (`EnsureThreadThunk`, `EmitThreadThunk`) already
  outlines a worker's entry over a packet; a child thunk is the same with
  pointers in the packet instead of images.
* `simd` versions already emit a body several times with a dispatch in
  front ([implementation.md §6.13](../implementation.md#613-functions-with-versions-simd-fn-and-simd-for)).
  The chunk loop a child runs is the loop such a version vectorizes.

Halide lowers its `parallel` dimension the same way: "The loop body is
lowered to a separate function ... we finally generate code that enqueues
the iterations of the loop onto a task queue, which a thread pool consumes
at runtime" ([halide-pldi13]).

### 2.4 Two body shapes the stack model allows

The recursion rule, "no function in the cycle may call into the cycle
while one of its nonfixed locals is in scope"
([spec §7.8](../goose_spec.md#78-recursion)), is the coroutine rule
([coroutines.md §2.2](coroutines.md#22-the-recursion-rule-is-the-coroutine-rule)),
and it is the rule for a body that runs on another thread's native stack
with no data stacks of its own: no nonfixed local, so nothing to put on a
stack the thread does not have. llm_frontier §4.3 states it as its rule 2.
Codegen already decides this per specialization: a body that builds
nothing on a stack "needs no `gs_sp`" and `EmitSpec` rejects one that
allocates without it ([implementation.md §6.4](../implementation.md#64-the-calling-convention-c3)).
That is the **stackless** shape.

The other shape is what the thread machinery already builds: a thread
program is compiled "as a separate program with its own stack assignment
(its own N′)", and "each thread carries a pointer to its own block of
N′ stacks" ([spec §11.2](../goose_spec.md#112-concurrency)). A body with
growable locals can be compiled the same way, as a **child program** whose
block a pool thread reserves once and keeps, and the functions it calls
specialize per program as they do for workers today ("any static stack use
specializes it again per program, like a template instantiation"). The
one difference from a worker is where its references point: into the
parent, which is what [2.1](#21-a-dormant-parent-freezes-every-lifetime)
makes safe.

### 2.5 Program instances, and what a pool thread must adopt

Every global that is not a static lives in one `gs_globals_t` per program
instance, reached through the thread-local `gs_gl` in a program with
workers, and a thread program's stacks are reached through the
thread-local `gs_stks` ([implementation.md §6.3](../implementation.md#63-globals-and-program-instances),
[§7](../implementation.md#7-the-runtime)). A pool thread running a child of
instance X sets its `gs_gl` to X's globals for the task and, for a
stackless child, its `gs_stks` to X's block (the child never allocates on
it, but a captured resizable global's header is read through `gs_gl`, and
a captured resizable local's header and stack arrive as free variables
either way). Two thread-local stores per task; nothing else about
instances changes. A child program's `gs_stks` is its own kept block. The
read-only statics (`static const` globals, string literals) are shared
already.

### 2.6 Backends without threads run the loop

Workers run under the in-process TinyCC backend through a per-thread area
the compiler hosts ([jit_threads.md](jit_threads.md)), but no pool is
built there. Neither `par` nor `simd`
has a meaning of its own, so under TinyCC and wasm a loop marked with
either runs as the plain loop, iteration by iteration on the calling
thread, and in any build `GOOSE_THREADS=1` does the same to every `par`;
the program's output is the same. This is also the debugging mode: a
marked loop that gives a different answer at `GOOSE_THREADS=1` or under
`goose run` has broken a rule the compiler should have caught, which is a
compiler bug, never a program bug. `goose run` keeps working on every
program; `goose build` parallelizes.

### 2.7 What the checker knows about effects today

What a body does to the world outside it is tracked in three places and
summarized in none: the checker's `FnSpec` summaries record shrinks,
grows, stores and return roots per specialization
([analysis_inventory.md §2](analysis_inventory.md#2-what-is-tracked-where));
codegen's `CollectSpecs` computes, to a fixpoint over the call graph, the
free variables and stack-owning globals a specialization reaches; the
optimizer records writes and address-taking per variable. What is missing
is the one-bit-per-kind summary that llm_frontier's `pure` proposes
([§3.4](llm_frontier.md#34-effects-pure-and-frames)): writes a global,
calls a queue or thread builtin, prints, calls an extern that is not
`pure`. A child body needs exactly that summary, over itself and its
callees, and it is the one piece of analysis both features share.

## 3. What others built

### 3.1 Thread level and lane level, side by side

| System | Thread level | Lane level | Who chooses the split | Nesting |
|---|---|---|---|---|
| ISPC ([ispc], [ispc-paper]) | `launch[n] f()` runs `n` tasks of a `task` function, `taskIndex`/`taskCount`; `sync` or the function's return joins them, "as in Cilk"; the task system is user-supplied C++ (pthreads, TBB, OpenMP, GCD, ConcRT backends in `tasksys.cpp`, [ispc-tasksys]) | `foreach (i = a ... b)` maps the domain onto the gang's lanes; `foreach_tiled`, `foreach_active`, `foreach_unique` for coherence and per-lane serialization; nested `foreach` is illegal | the programmer, both; the guide says to launch "many more tasks than there are processors ... but not so many that the overhead ... dominates" | lexical: `mandelbrot_tasks.ispc` computes a row span per `taskIndex` and runs `foreach` inside it ([ispc-mandel]); the span is padded "to avoid false-sharing" |
| Mojo ([mojo-matmul]) | `parallelize[calc_row](C.rows, num_workers)` over a runtime pool (`parallelism_level()`, [mojo-runtime]) | `vectorize[dot, nelts, size = C.cols]()` inside the row closure, `nelts` from `simdwidthof` ([mojo-vectorize]) | the programmer, both widths; `num_workers` is usually the core count | lexical, one closure inside the other |
| Halide ([halide], [halide-blur]) | `.parallel(y)` on a split dimension; the runtime's `halide_do_par_for` with a lazily started pool, the caller runs jobs too ([halide-pool]) | `.vectorize(x, 8)` on another split dimension | the programmer or the autotuner, in one schedule chain: `blur_y.split(y, y, yi, 32).parallel(y).vectorize(x, 16)` | one loop nest; "any dimension may be scheduled serial, parallel, or vectorized" ([halide-pldi13]) |
| OpenMP ([omp-parallel], [omp-for-simd], [omp-pfs]) | `#pragma omp parallel for` with `schedule(static[,chunk])`, `dynamic`, `guided`; the encountering thread is thread 0 of the team and runs iterations | `#pragma omp simd` with `safelen`, `simdlen`, `aligned`, `reduction` | the programmer; the combined `parallel for simd` "will first distribute the logical iterations ... across threads", then "each resulting chunk of iterations will then be converted to a SIMD loop" | one pragma for one loop, or `parallel for` outside and `simd` inside |
| C++17 ([cpp-policy], [cpp-draft]) | `std::execution::par` | `unseq` (C++20); `par_unseq` is both, and forbids "vectorization-unsafe" operations such as locking a mutex, which is undefined behaviour under it | the programmer, by policy tag; the library chooses the pool (libstdc++ needs TBB, [gcc9]; MSVC uses the Windows thread pool, [msvc-exec]) | none |
| TBB ([tbb-pfor], [tbb-part]) | `parallel_for(blocked_range, body, partitioner)` with `auto`, `simple`, `static` and `affinity` partitioners; work stealing; the calling thread participates | the C compiler's autovectorizer on the body | the programmer, with a grain rule: "grainsize iterations ... should take at least 100,000 clock cycles" ([tbb-grain]) | `parallel_for` inside `parallel_for` through stealing |
| Cilk ([opencilk-spec], [cilk5]) | `cilk_for`, divide-and-conquer over `cilk_spawn`/`cilk_scope`, `#pragma cilk grainsize`; a spawn costs "between 2 and 6 times the cost of a C function call" | Cilk Plus's `#pragma simd` and array notation, removed in GCC 8 and ICC 19.1 ([gcc8], [icc191]) | the programmer | lexical |
| Rust rayon ([rayon-join], [rayon-chunks]) | `par_iter_mut`, `par_chunks_mut`, `join`, `scope`; a global pool started lazily with one thread per logical CPU; `join` runs one closure on the caller and costs about 15 ns ([spice]) | the autovectorizer | the programmer | lexical |
| Chapel ([chapel-forall], [chapel-foreach]) | `forall`: the leader iterator runs a `coforall` over `dataParTasksPerLocale` tasks, one per core by default | `foreach`: "loop iterations are order-independent. This enables the compiler to vectorize"; the per-task inner loop of a `forall` is a `foreach` ([chapel-both]) | `forall` is one construct that gives both; `foreach` alone gives lanes; `coforall` is one task per iteration | automatic inside `forall` |
| Futhark ([futhark-perf], [futhark-msc], [futhark-ispc]) | `map`: the multicore backend chunks the outer parallel operation across threads, with two compiled versions of any nested parallelism chosen at run time | the ISPC backend turns the per-chunk sequential loop into a `foreach` | the compiler, both | automatic; the compiler flattens |
| Julia ([julia-threads], [julia-simd]) | `Threads.@threads` with `:static` (one task per thread) or `:dynamic` scheduling; a spawn costs "typically less than 10 microseconds" | `@simd` on the innermost loop, a promise that iterations "are independent and may be reordered" | the programmer, both | lexical |

Three shapes, then: two constructs placed by the programmer (ISPC, Mojo,
Julia, Cilk, rayon), one schedule naming both dimensions (Halide,
OpenMP's combined pragma), and one construct where the compiler or the
iterator decides (Chapel, Futhark). All three produce the same code for a
1-D kernel: contiguous chunks per thread, lanes within a chunk. They
differ in who writes the chunking. The measured gains from the two levels
together are the product of the two: ISPC's own suite on a 4-core AVX
machine goes from 4-8x with lanes alone to 15-33x with tasks as well
([ispc-perf]); Futhark's ISPC backend adds 1.7-9.5x on top of its thread
chunks for the kernels that vectorize and loses 20-40% on Barnes-Hut,
which does not ([futhark-ispc], [futhark-0-21-13]).

### 3.2 The safety rule: who may write what

Every system that lets children see a parent's stack blocks the parent in
a lexical construct ([2.1](#21-a-dormant-parent-freezes-every-lifetime)).
What they then do about writes splits three ways:

* **Capability types.** Rust's `Send`/`Sync` ([rust-sync]), Swift's
  `Sendable` ([se-0302]), Pony's `iso`/`val` ([pony-caps]), Verona's
  regions ([verona]): shared reads of immutable data are free, a write
  needs unique ownership of the whole value. None of them can express
  "iteration `i` writes `out[i]`". Rust gets it through the library,
  `split_at_mut` and `chunks_mut`, whose "chunks are mutable slices, and do
  not overlap" ([rust-chunks]), implemented once with `unsafe`; rayon's
  `for_each` takes an `Fn` closure, so a captured `&mut [T]` cannot be
  written through it at all, and `par_chunks_mut` or `par_iter_mut` is the
  answer ([rayon-foreach], [rayon-faq]). Swift considered allowing child
  tasks to mutate disjoint captured variables and declined: "Swift's
  `@Sendable` closure checking has to be conservative, unless we give it
  special knowledge" ([se-0304]); in Swift 6, disjoint writes to one array
  from child tasks are an error and the workaround is an unsafe buffer
  pointer ([swift-forum]).
* **Proof.** Deterministic Parallel Java proves it with region and effect
  annotations: "The value of `i` is different in each loop iteration, so
  the updates are all to disjoint regions" ([dpj-tutorial], [dpj]).
  ParaSail proves slice non-overlap at the call site ("Because the compiler
  can prove `Left > Right`, there is no overlap between the two slices")
  and forbids aliasing between any two parameters of which one is
  updatable ([parasail-qs], [parasail-embedded]). The compiler literature
  has the GCD and Banerjee tests and the Omega test for the general affine
  case ([gcd], [banerjee], [omega]); Goose's bounds-check prover is a
  domain of the same family, applied to a simpler question.
* **Assertion.** OpenMP, Chapel's `forall` ("the programmer asserts that
  the loop's iterations can execute safely in parallel", [chapel-forall-guide]),
  `#pragma GCC ivdep`, clang's `vectorize(assume_safety)`, Intel's `ivdep`:
  the programmer promises, and a wrong promise is undefined behaviour
  ([gcc-ivdep], [llvm-parallel]).

Goose has the second kind for free in its prover and the first kind in its
writability inference. The proposal uses both and never the third.

### 3.3 Pools

Every runtime surveyed starts its pool lazily, sizes it to the online
cores less one, and has the forking thread run a share of the work: ISPC's
pthreads backend launches "one fewer thread than there are cores, since the
main thread here will also grab jobs" ([ispc-tasksys]); libgomp's team
adds "current (master) thread to `threads[]`" and the outlined region is
called by the encountering thread itself ([libgomp-parallel],
[libgomp-team]); OpenMP's specification makes the encountering thread
thread 0 of the team ([omp-parallel]); Halide's `halide_do_par_for` has
the caller run jobs until its own is done ([halide-pool]); rayon's `join`
runs one closure on the caller ([rayon-join]); TBB's `execute` has "the
calling thread join[] the task_arena" ([tbb-arena]).

Between forks the workers spin and then park: libgomp spins 300,000 times
by default and 1,000 when oversubscribed ([gomp-spin], [omp-wait]); LLVM's
libomp spins for `KMP_BLOCKTIME`, 200 ms ([kmp-blocktime]); Halide's
condition variable "spins before blocking", which "helps reduce overhead
at the end of a parallel for loop" ([halide-pool]). The cost of not
spinning is the wake-up: a rerun of the EPCC microbenchmarks measures a
`parallel for` at 0.5-1 µs on 8 threads of a Ryzen 5950X with both
runtimes, and on an Apple M1, where libomp does not spin by default, 6.7
and 25.8 µs on 4 and 8 threads against 0.36 and 1.63 µs with spinning
forced on ([epcc-rerun]). The measurements of
[1.1](#11-what-share-nothing-costs-on-a-kernel) agree: a parked wake costs
1-2 µs per child, a spinning handoff a tenth of that.

Work stealing (Chase and Lev's deque, [chase-lev]) is what TBB, Cilk,
rayon and Julia use to balance uneven iterations and nested parallelism.
Halide does without: "The source does not implement classic work
stealing", one global mutex and a job stack ([halide-pool]), and Futhark's
multicore backend shares work statically at the top level and steals only
for nested or irregular parallelism ([futhark-msc]). For static kernels the
simpler pool is as fast, and it keeps the chunk-to-thread mapping fixed,
which [4.6](#46-results-reductions-determinism) wants.

### 3.4 Reductions

A float sum in parallel is order-dependent everywhere: OpenMP says "the
order in which values are combined are unspecified" and "there is no
guarantee that bitwise-identical results will be obtained" between runs
([omp-reduction]); rayon's `sum` is "not fully deterministic" for floats
([rayon-sum]); Julia's `reduce` has implementation-dependent associativity
([julia-reduce]). The fixes are a fixed combination order for a fixed
thread count (LLVM's `KMP_DETERMINISTIC_REDUCTION`, [kmp-blocktime]) and
Cilk's reducers, which keep "the left-to-right order" of the serial program
while leaving "the grouping (associativity) of the operations"
unspecified ([opencilk-spec], [opencilk-reducers]). Integer reductions are
exact in any order; that is the line Goose draws
([4.6](#46-results-reductions-determinism)). A float is a reduction only
where the program says so, with `reduce var`, and then in a fixed shape:
at most 256 blocks of equal share, 16 lanes per block, lanes and blocks
folded in order (spec §11.3). That is a deterministic reduction in the
sense of `KMP_DETERMINISTIC_REDUCTION`, but with the shape fixed by the
range alone rather than by the thread count, so the bits are the same on
every machine and from `simd for` and `par for` alike; the price is that
the sum may differ from the sequential loop's. Even within one iteration,
multiple updates accumulate together before reaching the initial value.

Every system names `min` and `max` among its reductions: OpenMP's
`reduction(min: x)` clause, Fortran 2023's `DO CONCURRENT ... REDUCE(MIN:
x)`, Chapel's `with (min reduce m)`; Numba recognizes `x = min(x, v)` in a
`prange` body instead, with the program seeding the identity, and Kokkos's
`MinLoc` and `MinFirstLoc` carry the index along, the first index on a tie,
so that an argmin is deterministic. Goose takes the recognized shape and
no clause: `x = min(x, e)` or `x = max(x, e)` with `std`'s two-argument
`min` and `max`, the variable first, so that every compare keeps the
variable on a tie and skips a `NaN` element as the sequential loop's does;
the variable second is refused, its ties and `NaN`s resolving the other
way. The result is a value the loop compared, so even a float comes out as
the sequential loop's up to the sign of a zero; a float is admitted as a
`reduce var` all the same, the lanes being what vectorizes a `simd for`
min and the shape being what the mark means. An argmin is a per-chunk
element in v1.

### 3.5 What to take

* The parent blocks in the construct; the construct is a loop. Rust's
  closure-based `scope` and Halide's and OpenMP's outlined loops are the
  shape, not Rust's original guard or ISPC's `launch`/`sync` pair, which
  Goose can add later as a statement form ([6](#6-options-side-by-side)).
* Disjointness by construction, as rayon's `chunks_mut` and ParaSail's
  slice splits give it, before disjointness by proof. The structural form
  costs nothing and covers partitioned work; the proof covers stencils and
  strided writes.
* The combined form for one loop (threads over chunks, lanes within),
  which every system converges on for 1-D kernels, and lexical nesting
  for two loops. The programmer names the level, `simd`, `par` or both,
  on the loop where the parallelism is; the compiler does not guess at
  loop nests it was not told about.
* Lazy pool, cores less one, caller runs chunk 0, spin then park, no
  stealing in v1.
* Integer reductions in any order; a float only as a `reduce var`, in a
  fixed shape of blocks and lanes; `min` and `max` as the recognized shape
  `x = min(x, e)`, the variable first; other float sums go through
  per-iteration elements.

## 4. The design

### 4.1 One construct, two levels

The construct is a `for` loop whose iterations the programmer declares
independent, with one or two words in front that say where those
iterations may run:

```goose
simd for i in n { ... }             // lanes: this thread, iterations on SIMD lanes
par for i in n { ... }              // threads: contiguous chunks on the pool, a plain loop in each
par simd for i in n { ... }         // both: chunks on threads, lanes within each chunk
```

Each takes every range form `for` has:

```goose
par for i in a..b { ... }           // a range
par for x in arr { ... }            // element copies: the body reads arr
par for &x in arr { ... }           // element references: iteration i owns arr[i]
par for &x, i in arr { ... }        // with index
```

The meaning is the `for` loop's. Both words are permissions, not
instructions: the compiler may run the iterations as the word says once it
has checked that doing so is unobservable, and may always run them
sequentially instead. `simd` on a loop is `simd` on a function
([spec §7.12](../goose_spec.md#712-simd-fn-versions-per-instruction-set))
scaled down to one loop, with the same rule: no meaning of its own, every
lowering computes what the baseline computes. The rules a body must meet
are the same for all three spellings and are in
[4.3](#43-what-a-body-may-touch) to [4.7](#47-aborts). The body is a
block of the enclosing function, as a `for` body is: it sees the
function's locals and parameters and the program's globals, declares its
own locals, calls what it likes, and ends with the iteration.

What the construct does *not* have: a thread count, a chunk size, a
schedule, a lane width, or a reduction clause. The thread count is the
pool's ([4.9](#49-the-runtime)), the chunking is static and contiguous,
the lane width is the C compiler's or the enclosing `simd fn` version's,
and a reduction is a shape the compiler recognizes
([4.6](#46-results-reductions-determinism)). OpenMP's `schedule(dynamic)`
and TBB's partitioners answer uneven iterations; Goose's answer is in
[4.9](#49-the-runtime), without syntax.

### 4.2 Which level a loop gets

The keywords decide; nothing is inferred from nesting or from the body.
The four ways to write it:

**Lanes only: `simd for`.** The loop runs on the calling thread, and its
iterations may be spread over SIMD lanes. In v1 that means the loop is
emitted with the C compiler's "iterations are independent" assertion
(`#pragma clang loop vectorize(assume_safety)`, `#pragma GCC ivdep`) and
`restrict` on the arrays it writes, so the vectorizer no longer has to
prove what the checker proved; its second lowering is
[4.11](#411-the-lane-lowering-a-body-compiled-to-lanes-and-masks)'s, where
the compiler makes the lanes itself and a branch in the body is a mask. No
thread is started, nothing is forked, and the loop
costs what a `for` costs to enter. This is the form for an inner loop
over pixels, for any loop that already runs inside a child, and for a
loop the programmer wants vectorized without threads:

```goose
fn scale(xs: f32[:], s: f32) {
    simd for &x in xs { x = x * s; }        // one thread; lanes; iteration i owns xs[i]
}
```

**Threads only: `par for`.** The range is cut into contiguous chunks, one
per pool thread plus the caller, and each thread runs its chunk as an
ordinary loop, which the C compiler may or may not vectorize as it would
any loop; no independence assertion is given, because `simd` was not
written. This is the form for an outer loop over rows or over `chunk`
indices, and the only form whose body may hold growable locals
([4.5](#45-stackless-and-stackful-bodies)):

```goose
fn count_distinct(rows: const i64[:], bits: i64, found: distinct i64[:]) {
    par for k in P {                        // threads; one chunk of rows each
        var table: Slot[>..] = [];          // growable: a child program, which has no lane form
        ...                                 // the body is in section 5
        found[k] = n;
    }
}
```

**Both on one loop: `par simd for`.** Chunks on threads, and each
thread's chunk loop is a `simd for`. This is OpenMP's `parallel for simd`
([omp-pfs]) and what every system in
[3.1](#31-thread-level-and-lane-level-side-by-side) emits for a 1-D
kernel; it is the form for a flat loop over a large array:

```goose
fn saxpy(ys: distinct f32[:], xs: const f32[:], a: f32) {
    assert(xs.len == ys.len);
    par simd for &y, i in ys { y = a * xs[i] + y; }
}
```

**Both on a nest: `par for` outside, `simd for` inside.** Rows on
threads, pixels on lanes; the blur in
[5](#5-the-query-engines-phases-written-out) is written this way. This is
ISPC's `launch` with `foreach` inside, Mojo's `parallelize` with
`vectorize` inside, Halide's `.parallel(y).vectorize(x)`. The outer
loop's chunks are bands of rows per thread, and the inner `simd for` runs
inside each child, on that child's thread.

What nesting does, and does not do:

* A `par for` that runs while its thread is already inside a child,
  whether written in the outer body or reached through a call, does not
  fork: it runs sequentially, as OpenMP's nested regions do by default. A
  function containing a `par for` may therefore be called from anywhere;
  from inside a child it costs a loop. The runtime knows from a
  thread-local flag, which the parent's own thread sets while it runs
  chunk 0 ([4.9](#49-the-runtime)).
* A `simd for` whose body reaches a `par for` is not vectorized: a fork is
  a call the lane lowering cannot inline, so the loop runs as written and
  the fork happens inside it.
* A `simd for` inside a `simd for` body is a plain loop in each lane. ISPC
  makes a nested `foreach` an error ([ispc]); Goose has nothing to gain by
  refusing it.
* A plain `for` around a `par for` forks once per outer iteration. The
  compiler does not hoist a fork out of a loop it was not told about; if
  the forks are the cost, mark the outer loop instead.

A reader knows a loop's lowering from its first word, and the compiler
never promotes a loop that was not marked. What llm_frontier §4.3
sketched as `par for` is this note's `par simd for`, with threads and
lanes named separately so that each can be asked for alone; its §4.4
option 2, the SPMD lowering, is the second lowering of `simd for`
([4.11](#411-the-lane-lowering-a-body-compiled-to-lanes-and-masks)).
Nothing else there changes except the thread pool, which is the one this
note specifies, and the admission rules, which are the ones below.

### 4.3 What a body may touch

Inside the body of any of the three spellings, with `i` the loop
variable:

* **R1. Captured places are read-only.** Every variable of the enclosing
  function and every global is `const` inside the body, as a by-value
  `for` binding is: no assignment, no `push`, no `resize`, no shrink, no
  write through a reference or slice read out of them. The diagnostics are
  the writability rule's.
* **R2. What this iteration owns is writable.** Three ways to own a place
  of one array's own storage, each stopping at a reference or slice stored
  in the place (where that points, the place's ownership says nothing
  about), one way per array, and two arrays owned at `i` being two
  storages (two views of one array, or two parameters without `distinct`,
  are refused):
  * the element a `for &x` form binds (`x` is `arr[i]`, and no other
    iteration binds it);
  * a chunk a chunking builtin hands out from a captured array or slice
    with `i` as its index, within one partition per array whose count or
    bounds is the same in every iteration
    ([4.4](#44-disjoint-writes-structural-first-proven-second));
  * a place indexed by an expression of `i` for which the prover shows
    that no other iteration reads or writes it
    ([4.4](#44-disjoint-writes-structural-first-proven-second)); `out[i]`
    is the trivial case.
* **R3. No effects but writes.** The body and everything it calls may not
  `qput`, `qget`, `qpoll`, `thread_spawn`, `thread_wait`, `print`,
  `write_stderr`, `exit`, or call an `extern fn` that is not `pure`. An
  iteration's only effect on the world is its writes to the places R2
  gives it; otherwise the schedule would be observable.
* **R4. No exits across the boundary.** No `return`, no `return … from`
  a function outside the body, no `break` or `continue` of an enclosing
  loop. `continue` of the marked loop itself ends the iteration; `defer`
  inside the body runs at the iteration's end.
* **R5. The body's own locals are its own.** A local declared in the body
  exists per iteration, on the thread's native stack or, for a nonfixed
  one, on the child program's stacks ([4.5](#45-stackless-and-stackful-bodies)).

**A loop inside another** (as built, December 21 2026). A marked loop in
the body of another, in one function, is held to R1 to R5 twice: with its
own index, and as a part of the outer body. Its mentions of what the outer
loop captures are the outer body's reads; a reduction of its own on a
variable from outside both is the outer loop's as well; and what its
iterations write at their index is one array for all of them, which must
be an outer iteration's own: declared in the outer body, the outer loop's
`for &x` element, or reached through the element or chunk at the outer
index (`g[j][i]`, or `row[i]` of a `row` that is `out.chunk(j, h)`). The
first version judged a statement by the innermost loop alone, so `par for
j in h { simd for i in out.len { out[i] = j; } }` passed with every thread
writing all of `out`, and a count accumulated in the inner loop came back
0, the outer loop having captured the variable by value. Found when the
`par simd for` lowering got a fixture of its own, with two more of the same
age: an element at the index was handed back writable through a read-only
argument (a `bytes_of` view, a `const` global through a reference); a
fork read an array's count from its header while the forking function
held the count in a local; and a function called from the body could read,
as a captured variable or a global, the array the iterations write, a
callee's summary having held its writes and not its reads.

**Typed storage** (decided December 21 2026). Goose is a safe language, so
a reference or slice leads to values of its pointee type, written as that
type and never read as another: two parameters neither of whose pointee
types is, or holds by value, a value of the other's are two storages, and
need no `distinct`, in the body and at a call that hands them to a
`distinct` parameter. `u8[:]` beside `i64[:]`, `Ray[:]` beside `Hit[:]`.
The one view that crosses types is `bytes_of`'s, read-only, and the
checker had it isolated already, for the shrink rules of §5.1 and §5.2,
which argue from types the same way: it is part of a value's provenance,
through variables, fields, globals, calls and results, and part of a
specialization's key, so a function is checked apart for a call that hands
it one. A parameter that may be a byte view, or whose pointee holds
references, is told apart from nothing by its type and keeps the first
version's answer. Twenty routes by which a view of the written array can
reach a kernel are fixtures (`test/errors_tc/par_for_byte_view_*.goose`),
each refused.

**What the review found** (December 21 2026). An independent pass over the
checker, told only to get a racy loop accepted, found fourteen ways, all
but one as old as the feature. They come down to four omissions:

* *The index was an ordinary binder.* Written through a reference
  (`zero(i)`), every iteration came to own `a[0]`. A marked loop's index is
  read-only now, by any path. In the same vein, a `const` field above the
  indexed array was forgotten when the element was handed back writable,
  and a chunk's count could vary through a function or block that read the
  index.
* *A callee was judged by what it names.* What it reaches through
  references was nobody's: a slice in a holder it is handed, a link out of
  the iteration's own element, a slice it loads out of a global, a
  reference it returns. The summary of a specialization now has the roots
  it reaches by loading (`outerloads`) and the parameter classes it writes
  (`classwrites`), and the call is where what the arguments hold is read
  and, where the callee writes there, refused. A field that is only read
  through is declared `const`, which is what makes "this function cannot
  write through it" a fact of the type; without it the checker would have
  to follow references through every binding and merge in the callee.
* *A parameter was never a variable of another activation.* A nested
  function and a block see variables of the function around them beside
  their own parameters, and the two can be one array, `distinct` being a
  claim about one call's arguments. Nor was `distinct` checked against
  what another argument holds a reference into, which the callee then took
  for told apart.
* *A root that only bounds was read as a storage.* A null root that only
  bounds, which is what a load out of a global gives while later globals
  are unchecked, counted as static data, and a root struct's fields, roots
  of their own, were not parts of the struct. A bound is now anything at
  least as outer, as the lifetime rules already read it (`MayAliasRoots`).

The one the day's own work had added: under two marked loops, a path that
indexed at the outer index, then at anything, then at the inner index
passed as owned, so `g[j][k][i]` and `g[j][i][k]` crossed.

A second pass, against the fixed checker and told what the first had
found, came back with fourteen more, one a mistake of the first round's
fixes (two fields of a root struct kept apart even where a root only
bounded, so a slice held in one field and viewing another passed). The
rest sit one step past the first round's: a nested function inside the
callee doing the write; a write by `++`, by `take` or `replace`, by
`to_bytes(a, out)`; a load by a `for` over slices, or by `format`
following a reference; a holder two loads away; a holder passed on by a
function that is not in the loop; a slice coming back from a callee that
loaded it out of the iteration's copy of a holder; a length read through
a reference while the owning iteration grows the array; a recursive cycle
of three functions, whose summaries need a round more than its lifetimes;
and a chunk count that two different functions of one name compute. The
pattern in both passes is that every rule had been written for the
construct at hand and held there, and failed for the same thing reached
another way. What closes a class rather than a case is where the fixes
ended up: one place that says what a load reaches (`NoteLoaded`), one
that reads an alternative that only bounds (`ParAlts`), one summary per
kind of effect that every producer feeds. A third pass is the way to find
out whether that is enough.

Each is a fixture in `test/errors_tc/par_for_*.goose`, and what the rules
still accept through calls is `test/codegen/par_for_summaries.goose`. Two
programs the checker accepted and the code generator did not are fixed
with them: a root struct's field in an outlined body, and a function with
a `par for` inlined into a global's initializer.

R1 and R2 are one rule: a write is accepted if its place is owned by the
iteration. R3 is the effect summary of
[2.7](#27-what-the-checker-knows-about-effects-today). R4 is what `return
from` already tracks per specialization (`FnSpec::needs`), with a new
target that is never allowed. The reader of a `par for` learns from the
keyword alone that nothing in the body touches anything another
iteration can see, which is what the issue's point 1 to 3 asked the
compiler to check.

A body that violates R1 is the common first attempt, and the diagnostic
should say what to do: "`total += x` in a `par for` writes a variable of
the enclosing function; make `total` a reduction (an integer accumulated by
one operation, [4.6](#46-results-reductions-determinism)) or write a
per-iteration element `partials[i]`".

### 4.4 Disjoint writes: structural first, proven second

Two sources of "no other iteration touches this place".

**Structural.** Three builtins, on any array-family value or slice, whose
disjointness the checker knows as a fact about the builtin, not something
it proves:

| Builtin | Meaning | Disjointness |
|---|---|---|
| `a.chunk(k, n) -> T[:]` | the `k`-th of `n` contiguous runs of `a`, lengths differing by at most one, covering `a` | distinct `k` give disjoint runs |
| `a.chunk_at(bounds, k) -> T[:]` | `a[bounds[k]..bounds[k + 1]]` for a `bounds: const i64[:]` that is non-decreasing and within `a` | distinct `k` give disjoint runs; the bounds are checked once at the fork (monotone and in range), as an index type is checked once when made |
| `for &x in a` | the element `a[i]` | distinct `i` give distinct elements |

Inside a `par for k in n`, `out.chunk(k, n)` is a writable slice of `out`
that this iteration owns, and `src.chunk(k, n)` is a read-only view of
`src` (R1) of the same shape. Any number of arrays can be chunked the same
way, which is how a scan reads one column and writes another, and how a
probe reads keys, reads a shared table, and writes matches; each array is
chunked one way in the loop, within a partition whose count or bounds is
the same in every iteration, and the arrays are two storages, which for two
parameters `distinct` on one of them says. The equal-parts
form is rayon's `par_chunks_mut` ([rayon-chunks]); the bounds form is what
a partitioned hash table or a CSR row structure needs, and its one check at
the fork is the price of taking a runtime array as the partition.

Outside a `par for` the same builtins are ordinary slicing. They are
useful on their own (`for k in n { let part = a.chunk(k, n); ... }`) and
cost nothing to add to the standard library today, ahead of the construct.

**Proven.** The two-iteration check of llm_frontier §4.3 rule 3 and
[analysis_inventory.md §5.6](analysis_inventory.md#6-loops-two-iteration-check-instead-of-name-scans-small-effort-independent):
for `i1 < i2`, every write place of iteration `i1` is disjoint from every
read or write place of `i2`, judged in the bounds-check prover's domain
(`Lin` bases and offsets). It admits `out[i]`, `out[i * 4 + b]` for `b in
0..4`, `dst[y * W + x]` for `x in 1..W - 1`, and a row slice
`dst[y * W..(y + 1) * W]` taken inside the body, since `y1 + 1 <= y2`
gives `(y1 + 1) * W <= y2 * W`. Arrays reached through two captured
references of the same type need `distinct` roots
([llm_frontier §4.1](llm_frontier.md#41-distinct-roots-as-restrict)) or
the check fails; writes to two different arrays need nothing. The
structural builtins are the cases this prover would find hardest
(division by `n`, a runtime `bounds` array), which is why they are facts
rather than theorems.

Rust's experience says the structural form is what most parallel code
uses, and Swift's says a language that offers only the capability form
leaves disjoint array writes to unsafe code
([3.2](#32-the-safety-rule-who-may-write-what)). DPJ shows the proof form
is sound and expressible ([dpj-tutorial]). Goose can have both, and in
that order.

### 4.5 Stackless and stackful bodies

**Stackless.** A body whose locals are all fixed-size, through every
function it calls, needs no data stack: it is the recursion rule's shape
([2.4](#24-two-body-shapes-the-stack-model-allows)). It runs on a pool
thread's native stack, reserves nothing, and may be a `simd for`. This is
every kernel in the issue's list (scan, filter into a chunk with a count,
partition into chunks of a table, probe, merge of per-worker states), the
blur and Sobel of `samples/22_image_filters.goose`, Mandelbrot rows, and
the particle update.

**Stackful.** A body with a nonfixed local (a scratch `u8[>..]`, a local
hash table, a `str()` result) is compiled as a **child program**: its own
stack assignment with N″ stacks, like a `thread_fn`'s N′
([spec §11.2](../goose_spec.md#112-concurrency)), with these differences:

* Its references and slices point into the parent, and it copies no
  globals and no arguments: it receives the parent's environment by
  pointer, as a stackless body does.
* Each pool thread reserves one block of N″ stacks the first time it runs
  a child program, where N″ is the largest any child program in the
  program needs, and keeps it for the program's life. Between tasks the
  block is rewound to its base, which keeps its pages committed
  ([spec §1.2](../goose_spec.md#12-memory-model)), so the second pass pays
  no page faults; `trim_memory()` from the parent would ask the pool to
  trim its blocks too. This is the issue's point 4.
* The chunk the parent's own thread runs needs no block: from the
  parent's point of view it is a call, and its nonfixed locals go on the
  parent's stacks above the parent's watermarks, where a callee's would.
* It runs on threads only: `par for`, never `simd for` or `par simd for`.
  A nonfixed local has no lane form.
* `hardware_threads()` already reports "no more workers than the
  implementation's address space for data stacks holds beside the main
  program" ([spec §11.2](../goose_spec.md#112-concurrency)); the pool's
  size for child programs is capped the same way, with N″ in the place of
  N′. A stackless pool has no such cap. The budget is 32 TB by default and
  a block is N″ times 2 GB, so the cap is in the thousands and never
  binds on a pool the size of the core count.

The programmer sees one rule: "a body with growable locals may be `par`,
not `simd`". The compiler sees two specializations of the
same body shape it already has (a function in the main program, a function
in a thread program), and one new one (a function in a child program,
whose stack indices are its own and whose globals are the parent's).

### 4.6 Results, reductions, determinism

How a value gets out of an iteration, in order of preference:

1. **An element.** `found[k] = n`, `partials[k] = acc`, `states[k] =
   state`: a fixed-size result per iteration into a parent array, owned
   by R2's trivial case. This is how per-worker counts, per-worker
   aggregation states and per-chunk float partial sums come back, and the
   parent combines them in whatever order it writes down, so a float sum
   is deterministic because the program chose its order.
2. **A chunk, partially filled.** A filter writes the survivors of its
   input chunk into the same-shaped output chunk and reports the count
   (example in [5](#5-the-query-engines-phases-written-out)); the parent
   compacts, or the next phase takes the counts as its bounds through
   `chunk_at`. Memory is the input's size, the output is written in place,
   and nothing is copied. This is the GPU and ISPC idiom for compaction.
3. **An integer reduction.** `total += f(i)`, `count++`, `bits |= m`,
   `best = max(best, v)` (`std`'s two-argument `max`, the variable
   first): a local integer of the enclosing function accumulated by one
   associative operation and not otherwise read in the body. The compiler keeps one accumulator per chunk and combines them in
   chunk order at the join. Integers are exact in any order, so the result
   is the sequential result. A float is admitted only as a `reduce var`,
   whose declaration accepts a fixed shape of accumulation that is not the
   sequential one: at most 256 blocks of equal share, 16 lanes per block,
   the lanes and then the blocks folded in order (spec §11.3), so the bits
   are the same under every thread count and from `simd for` and `par for`
   alike, and the schedule stays unobservable. A float sum that must be
   the sequential one goes through (1), where the order is the program's.
   This is the exactness rule of `simd` ([spec §7.12](../goose_spec.md#712-simd-fn-versions-per-instruction-set))
   applied to threads, and it is stricter than every system in
   [3.4](#34-reductions) because Goose's claim is that the schedule is
   unobservable, not merely that the answer is close.
4. **A growable result of a child program.** A body that builds a
   `T[>..]` and wants it kept has no place to put it: the parent's arrays
   cannot grow (R1), and the child's stacks are rewound at the iteration's
   end. The v1 answer is (2): size the output from the input, write into a
   chunk, report a count. A later `par for k in n into out { ... }` form,
   which appends each iteration's result image to `out` in iteration
   order at the join, is one copy per result on the parent's thread, the
   `qget` copy without the queue and without the input copies; it is
   listed in [8](#8-open-questions), not proposed.

Determinism follows from the rules: iterations have no effects but writes
to places only they own (R1 to R3), reductions are exact or in a shape the
range alone fixes, and the chunk count never changes a result. A program may therefore be run with
`GOOSE_THREADS=1`, under TinyCC, or on a machine with another core count,
and print the same bytes.

### 4.7 Aborts

llm_frontier §4.3 required the body to be `abortfree`, so that no
iteration could end the program at a schedule-dependent moment. For the
thread level this note relaxes it, because the code the issue wants to
run has bounds checks the prover cannot always remove, and the relaxation
costs exactly one thing:

* An abort in a child (a failed check, an `assert`, `abort(msg)`, a
  division by zero) ends the program as an abort on main's thread does.
  Whether the sequential loop would have aborted is a property of the
  program, not of the schedule: every iteration runs in every schedule,
  and the iterations before the aborting one have no observable effect but
  their writes, which a dead process does not show. What *is*
  schedule-dependent is **which** abort is reported when two or more
  iterations would abort, and the spec says so: the message is one of
  them, unspecified which.
* If the program instance is a contained worker
  ([reference §22](../reference.md#22-threads)), the abort must end that
  worker and not the process. The pool thread records the abort and
  finishes its chunk early; the parent's thread, at the join, raises it as
  its own, after which the existing contained-abort path runs unchanged.
  Other children finish their chunks, which are bounded.
* Stack overflow on a pool thread's native stack, `exit(code)` and runtime
  failures end the program, as they do for workers.

For `simd for` the same rule holds, and an earlier draft's stricter one,
that a body compiled to lanes must keep no check, is withdrawn. A kept
check in a lowered body is a vector compare under the mask and a branch to
the abort, cheaper per element than the scalar check
([4.11](#411-the-lane-lowering-a-body-compiled-to-lanes-and-masks)); the
abort reported is the lowest failing lane's of the first check to fail,
which is one of the iterations' aborts, as above. Under the assertion
lowering a kept check means what it means in any loop: the C compiler
vectorizes around it or does not.

### 4.8 In the spec

A new section beside §11.2, stating:

* A loop marked `simd`, `par` or `par simd` computes what `for` computes;
  an implementation may run its iterations in any interleaving on any
  number of threads of the same program instance (`par`), on SIMD lanes
  (`simd`), or sequentially; the program's output, aborts and exit status
  do not depend on which.
* Admission: R1 to R5, the chunking builtins and their facts, the core of
  accepted index shapes for the proven case (as §7.14 lists shapes for
  `checkfree`), the reduction shape, the abort rule.
* Nesting: a `par for` that runs inside a child is not a fork; it runs
  sequentially. A `simd for` inside a child is a lane loop on that child's
  thread.
* Inside a `thread_fn` worker, the rules are the same; the pool is the
  process's ([4.9](#49-the-runtime)).
* The data-race promise, restated: a program has no data race because
  threads share nothing (§11.2) and because the iterations of a marked
  loop write only places the compiler showed they alone own. Both are checked;
  neither is trusted.

Nothing about queues, workers or globals changes.

### 4.9 The runtime

A few hundred lines of C beside `runtime_threads.h`:

* **The pool.** `hardware_threads() - 1` native threads, created at the
  first fork of the process, never destroyed, parked between forks on one
  word (`WaitOnAddress` on Windows, [waitonaddress]; a futex on Linux,
  [futex]; `os_sync_wait_on_address` or a condition variable on macOS)
  after a bounded spin. Native stacks
  the size of main's: Windows gives a created thread the executable's
  reserve (64 MB since `goose build` sets it); POSIX needs
  `pthread_attr_setstacksize`, since a default pthread stack is 8 MB on
  glibc and 512 KB on macOS, and a child body may call anything.
* **A fork.** The parent writes a job (the outlined function, the
  environment pointer, the range, the chunk count), bumps the generation
  word, wakes all, runs chunk 0 itself, then waits on a done counter. A
  child adopts the parent's `gs_gl` and stack block
  ([2.5](#25-program-instances-and-what-a-pool-thread-must-adopt)), runs
  its chunk, increments the counter, and wakes the parent when it is the
  last. Fork is a release, join an acquire; nothing else in the program
  needs an atomic. The whole protocol is `bench/fork_cost/pool_cost.c`,
  which the numbers in [1.1](#11-what-share-nothing-costs-on-a-kernel)
  come from.
* **Chunks.** Static and contiguous: chunk `c` of `P` is
  `range.chunk(c, P)`. For uneven iterations (Mandelbrot rows), a second
  mode claims fixed-size blocks from an atomic counter; the mapping of
  blocks to threads then varies, but no result depends on it
  ([4.6](#46-results-reductions-determinism)), so the mode is a runtime
  choice (`GOOSE_PAR_BLOCK=n`) and never syntax. No stealing in v1.
* **Busy pool.** A fork claims the pool threads that are idle at that
  moment and runs the remaining chunks on its own thread. A pool thread
  never forks, nor does the parent's thread while it runs chunk 0
  ([4.2](#42-which-level-a-loop-gets)), so no thread waits on the pool
  from inside a task, and there is no deadlock to reason about. A
  `thread_fn` worker that forks uses the same pool; with several workers
  forking at once the pool is shared and the cores are oversubscribed at
  worst, as they would be under OpenMP's nested regions.
* **Stack blocks for child programs.** One per pool thread, reserved on
  first use, N″ regions, rewound after each task, trimmed on request
  ([4.5](#45-stackless-and-stackful-bodies)).
* **False sharing.** Two chunks that meet in one cache line cost a few
  bounces at the boundary and nothing else; ISPC pads its spans "to avoid
  false-sharing" ([ispc-mandel]). A `chunk` of a byte array could round
  its boundaries to 64 bytes; this is a tuning, not a rule.
* **Knobs.** `GOOSE_THREADS=n` (1 runs every `par for` sequentially),
  `GOOSE_SPIN=n` spins before parking, both read once at the first fork.
  No API: a program that wants fewer threads is asking for a deployment
  setting, as `OMP_NUM_THREADS` is.
* **Not provided.** Per-child state, thread ids visible to the program,
  barriers inside a body, atomics, and the GPU-style workgroup features of
  llm_frontier §4.5. None has a sequential meaning.

### 4.10 What the compiler needs

| Where | What | Exists | New |
|---|---|---|---|
| parser | `simd for`, `par for`, `par simd for` in `for`'s forms | `for`, `simd` | one keyword, one new position |
| checker | R1: captured places `const` inside the body | writability inference, by-value `for` bindings | a boundary that re-views every captured variable, ~100 lines |
| checker | R2 structural: `chunk`, `chunk_at`, `for &x`; the fact that these are owned | slicing, `for &x` | three builtins with a "disjoint per index" mark, and the ownership check at a write, ~200 lines |
| checker | R2 proven: two-iteration disjointness | the prover's domain, `HandedApart`, `DistinctTypes` | the judgement and its diagnostics, ~1,000 lines (llm_frontier's estimate) |
| checker | R3: effect summary over callees | reachable globals (codegen), writes (optimizer) | one summary per specialization, shared with `pure`, ~300 lines |
| checker | R4, R5, reductions, aborts, nesting | `needs` for `return from`, cycle rules | ~200 lines |
| codegen | outline the body with an environment struct; the chunk loop; the fork call | nested-function free variables, thread thunks, `simd` versions | ~400 lines |
| codegen | child programs: a third program kind | thread programs' per-program specialization and stack numbering | ~300 lines |
| codegen | `simd for`: `restrict` from `distinct` roots and an independence assertion on the loop | §4.1's `restrict`, `simd` versions | ~50 lines |
| codegen, runtime | `simd for`: the lane lowering ([4.11](#411-the-lane-lowering-a-body-compiled-to-lanes-and-masks)) | the scalar emitter for uniform subexpressions; `simd fn`'s versions for the lane count; the vector types of implementation.md §6.14 | an emitter of 2,500-3,500 lines; a lane layer of ~500 lines over vector extensions and ~1,500 generated for MSVC |
| runtime | the pool, forks, stack blocks, knobs | `runtime_threads.h`'s threads and regions | ~300 lines of C, three platforms |
| spec, reference, tests | the section, the diagnostics, `test/errors_tc` fixtures per rule, a `--par-test` report | | |

The first row group that ships, structural R2 plus R1, R3 to R5, the
outlining and the pool, is about 1,500 lines of compiler and runtime and
no new analysis. It is enough for every phase in
[5](#5-the-query-engines-phases-written-out).

### 4.11 The lane lowering: a body compiled to lanes and masks

The assertion lowering of [4.2](#42-which-level-a-loop-gets) leaves the
vectorizing to the C compiler, which does it for a straight-line body and
some `if`s and for nothing else: not for a loop inside the body whose trip
count differs per iteration, not for an early exit, not reliably for a
branch with a store in it. Those are the bodies ISPC exists for
([ispc-paper]), and its answer is the one proposed here: the compiler
itself rewrites the body to run `W` consecutive iterations at once, a
*lane* each, turning every value that differs between them into a vector
and every branch on such a value into a *mask*. The C compiler then gets
straight-line vector code, which it compiles as written.

The rules of [4.3](#43-what-a-body-may-touch) are that transformation's
preconditions, and the checker enforces them today: the iterations are
independent, so any interleaving of them is unobservable, a statement-wise
one included; every Goose call in the body is inlined, so the body is one
piece of code with no call to hand a vector to; and a body has no growable
local. Nothing is added to the language. In particular the programmer
writes no `uniform` or `varying`, ISPC's qualifiers on every declaration:
with the body in one piece, which values differ between iterations is
found, not declared.

**Shapes.** Each value in the body has one of three shapes.

| Shape | What it is | In C |
|---|---|---|
| uniform | the same in every iteration: a captured variable, a literal, anything computed from those alone | one scalar, emitted as it is today |
| linear | the loop variable, and a linear value plus or minus a uniform one, or widened by a cast: lane `l` holds lane 0's value plus `l` | one scalar; never a vector until arithmetic needs one |
| varying | one value per lane | a vector of the value's own type, `W` lanes |

A local is varying if anything assigned to it is, or if any assignment to
it runs under a varying condition (two iterations might then disagree on
whether it happened); the shapes are the least fixed point of that over
the body. A `let` bound to a linear value stays linear, which is what
keeps `a[i]`, `row[x - 1]` and `dst[y * W + x]` runs of consecutive
elements and not gathers. Linear ends where lanes could wrap apart: 64-bit
`+` and `-` of a uniform and widening casts keep it, and anything else of
a linear value, a multiple of the loop variable included, is varying.

**Values.** A lane holds a number or a bool. A struct of them that is
varying is a vector per leaf, nested structs flattened, so `float3`
arithmetic is three vector operations and no layout changes; one that is
uniform stays the C value it was, and is splatted leaf by leaf where a
varying one meets it. A fixed array the body declares is a C array of such
vectors where something varying is stored in it, indexed where the index
is uniform. A reference to a variable of the body, to a field of one or to
the loop's own element is another name of that place, resolved at each use
and never a pointer. Slices, optionals and variants are uniform, or the
statement that holds a varying one runs lane by lane (below).

**Control flow.** A condition that is uniform stays a C `if` or loop
around the lowered statements. A varying one is a mask, the set of lanes
for which the scalar loop would be running the statement at hand:

* `if c { A } else { B }`: `A` runs under `m & c` and `B` under `m & ~c`,
  where `m` is the mask the `if` runs under. What that costs is chosen by
  the arms. Two arms that are values are both computed and selected
  between. Two arms that only assign locals (`if`s of the same kind inside
  them included) are both computed for every lane, with one select per
  local at the end. A short arm, stores and a closing `break` or `continue`
  among its statements, runs under its mask without a test. Both hold only
  for arms that are cheap: an operation counts 1, a load 4, a division or a
  square root 6, and an arm may cost 24 (the two arms of a merge 36). Any
  other arm is skipped when its mask is empty, and that test, "any lane?",
  is then the only branch the construct costs. The test is not free: where
  lanes often disagree it mispredicts.
  ISPC's code for a Collatz walk with a short `if`/`else` loses to the
  scalar loop at SSE2 and AVX2 for that reason, and the same kernel here
  with every arm behind a test runs at 0.47x, 0.84x and 1.29x of the
  scalar loop where the selects run at 0.59x, 1.38x and 1.64x
  ([4.13](#413-measured-a-lowered-body-against-ispc)).
* Under a mask, an assignment to a variable declared outside it keeps the
  old value in the other lanes (a blend); a store to memory is a masked
  store; a check looks at the masked lanes only. A variable declared under
  the mask needs none of that.
* `while c { B }`: a lane leaves the loop when `c` fails for it, and the
  loop runs while a lane remains. Its variables hold, for a lane that has
  left, the values it left with.
* `break`, `continue` and the `return` of an inlined function take their
  lanes out of the masks of everything up to the construct they leave,
  until that construct ends (`break`, `return`) or begins its next
  iteration (`continue`). One mask of departed lanes per construct is the
  whole bookkeeping.
* `a && b`, `a || b`: where `b` can neither abort nor write, both are
  evaluated and combined; otherwise `b` runs under `a`'s mask, as the
  nested `if` it abbreviates.

**Memory.** By the shape of the index into a captured array or slice:

| Index | Read | Write |
|---|---|---|
| uniform | one scalar load | not owned, so the checker has refused it |
| linear, stride 1: `a[i]`, `a[i + u]`, the `&x` of the loop | one unaligned vector load | one vector store; under a mask a masked store, or load, blend, store (the elements are the vector's own iterations', so nothing else writes them) |
| linear, an element that is a struct: `ps[i].vel.x`, the `&p` of the loop | a strided load of each leaf field that is read; the struct keeps its layout in memory | a strided store of each leaf that is written |
| varying: `table[h]` | a gather, the hardware's under AVX2 and AVX-512 for elements as wide as the unit; a lane that is off reads nothing | cannot arise: only the element at `i` is owned, and `a[h]` is not |

The last cell is worth a sentence. Scatters are where SPMD compilers lose
both speed and safety (two lanes writing one element), and the ownership
rule has already ruled them out: a lowered body writes memory only at its
own lane's element.

The element a `for &p in ps` binds is a variable of the lanes for the
iterations of one vector, where the body reaches the array only through
`p`: each leaf the body reads is loaded once, each leaf it writes is
stored once at the end, and everything between is registers. That is why
an array of structs costs little here. ISPC's code for the same particle
update reads and writes field by field through gathers and scatters, and
is slower than its own scalar code at AVX2
([4.13](#413-measured-a-lowered-body-against-ispc)).

**Checks and aborts.** A bounds check BCE kept is one vector compare of the
index with the length under the mask and one branch to the abort, which
reports the lowest failing lane as the scalar check would have; for a
linear index it is two scalar compares, of the first and the last lane. A
division's zero test, an `assert` and an `abort(msg)` have the same shape.
The spec already leaves open which abort is reported when two iterations
would abort ([4.7](#47-aborts)), and an abort that comes before another
lane's later writes shows nothing, the process being gone. What a lane
that is off must never do is fault: so a gather's index and an integer
divisor are made harmless in those lanes, a contiguous load under a mask
first tests that the whole run lies inside the array (and loads lane by
lane where it does not), and an extern is called for active lanes only.
A uniform subexpression that can abort and sits under a mask is computed
once, behind an any-lane test.

**Exactness.** Each lane computes the scalar operation. IEEE addition,
subtraction, multiplication, division and square root are correctly
rounded at any vector width, and contraction is off in the whole
translation unit (implementation.md §6.13); integer operations wrap at
their own width, shift counts are masked, `%` is Euclidean by the same
formula, and a float-to-integer cast is the hardware conversion where every
active lane is in range and the scalar function elsewhere. So a lowered
loop leaves the bits the scalar loop leaves. That is what lets the
iterations a whole vector does not cover, a debug build, TinyCC and
`-DGS_SPMD=0` run the scalar loop instead, and it is what the
differential fuzzer checks (`test/spmd_fuzz.py`: a generated body, the
scalar loop against the lowered one at SSE2, AVX2 and AVX-512). Two
exceptions are the ones the language has already: `mul_add`, and a
`reduce var`'s stated order. A third is not the lowering's: which NaN an
operation returns, its sign and payload, is the C compiler's choice and
already differs between two optimization levels of the scalar loop
([4.14](#414-what-the-fuzzer-found-in-the-c-compilers)), so "the
same bits" is said of everything but a NaN's sign and payload.

**Lane count.** A lowered loop has a *lane unit* of 8, 16, 32 or 64 bits,
the width of the narrowest varying number in it but no less than a quarter
of the widest, so that no value takes more than four registers (an array
of bools does not count), and `W` is the register width over the unit: 8
lanes of `f32` under AVX2. A wider value takes more registers per vector,
an `i64` in a unit-32 loop two. That matters more in Goose than in ISPC,
whose integers are 32 bits by default where Goose's are 64: the Mandelbrot
of [4.13](#413-measured-a-lowered-body-against-ispc) with an `i64`
iteration count took 1.5 times as long as with an `i32` one (ISPC's code
for it takes 1.3 times as long). The remedy is built: such a value is
computed in 32-bit lanes wherever it is proven to fit ([4.15](#415-sixty-four-bit-integers-in-lanes)).

**Calls.** A Goose callee is inlined (the existing rule), and its `return`s
are masks as above. An `extern pure fn` the lane layer has an operation for
(`sqrt`, `abs`, `floor`, `ceil`, `trunc`, and `binary`'s bit casts between
floats and integers) is that operation; any other (`sin`, `exp`, `pow`) is
called once per active lane, which is exact and slow, and reported. Fast
transcendental functions are then a library matter: written in Goose they
are inlined and lowered like any body, with the same bits in the scalar
loop, which is how ISPC's own math library is built (the option-pricing
kernel of [4.13](#413-measured-a-lowered-body-against-ispc) carries its
own `exp` and `log`). `std`'s `min`, `max` and `abs` are Goose functions,
so they arrive as compares and selects, which clang folds back into the
instructions (`minps`, `pmaxsd`, `pabsd`); `clamp` keeps a compare and a
blend.

**Lane by lane.** A statement that has no vector form runs once per lane
that is on, through the scalar emitter, on C copies of the lanes'
variables it names, with those it may write stored back: a call the
optimizer left (one of several results, or past its nesting limit), a
`match` on a varying value, a reference to an element of a body-local
array. It must not be left by a jump, and what it declares must be
numbers, bools or structs of them; otherwise the loop is not lowered. The
report names each such statement with its line, because that is where a
lowered loop is slower than it reads: the ambient-occlusion kernel's
`ortho_basis`, a call of three results, is 3 to 6% of its time.

**Reductions.** An integer reduction keeps a vector accumulator and folds
its lanes after the loop, exact in any order. A float `reduce var` is
already defined as 16 lanes per block (spec §11.3), which is `16 / W`
vector accumulators at 4, 8 or 16 lanes: the shape was chosen so that
lanes compute it. One accumulation waits for the last, so a short body is
written out several times over, each copy with accumulators of its own.
Not every reduction gains: a C compiler that vectorizes a plain sum itself
does it as well, so where the lanes run is decided by the body, the
compiler and the register width, from measurements
(`bench/spmd/REDUCTIONS.md`).

**What is not lowered.** Where a body holds something the lowering does not
cover, the whole loop keeps today's lowering, the scalar loop under the
pragma, and stays correct; `--simd-report` says which construct and
line. After stage 2 that is: a statement with no vector form that a jump
leaves, in practice a `match` on a varying value with a `break`, `continue`
or `return` in an arm (7 to 9% of the fuzzer's loops, and no kernel's); a
varying slice or chunk (`a.chunk(i, n)` in a `simd for`, each lane with a
run of its own); a loop binder of an index type or of a type of its own; a
`defer` in the body; and a body holding something the compiler cannot emit
twice (its uniform parts are written by the scalar emitter once for the
vector loop and once for the scalar one). None of these is a wall: each is
a construct the emitter has not been taught, and the scalar loop is always
there ([7.1](#71-the-lane-lowering-in-stages)).

**Where it sits.** After the checker, the optimizer and BCE, in codegen: a
second emitter for one construct (`codegen_spmd.h`), entered from
`ForLoop::CgStmt` for a `simd for` and from the outlined chunk function
(`EmitParBody`) for a `par simd for`, whose counter starts at the chunk's
first iteration. It classifies the body first, and
either emits the vector loop followed by the scalar loop for the
iterations left over, or declines. Uniform subexpressions go through the
existing emitter. No pass before codegen changes, and no rule of the
checker. The scalar loop after a lowered one has fewer iterations than a
vector holds, so under clang it is marked not to be vectorized, which also
keeps it clear of [4.14](#414-what-the-fuzzer-found-in-the-c-compilers)'s
miscompile. Where the layer is off (TinyCC, a debug build, MSVC until its
layer exists) the scalar loop is emitted exactly as it was before the
lowering existed, counter in its head: MSVC's vectorizer no longer
recognizes the loop when the counter is declared ahead of it.

**Against ISPC**, for a reader who knows it:

| | ISPC | Goose `simd for` |
|---|---|---|
| which values differ per lane | declared: `uniform`, `varying` | inferred |
| a call with varying arguments | a second calling convention, with a mask argument | does not exist: bodies are inlined |
| independence of iterations | assumed: a `foreach` that races is the programmer's bug | checked ([4.3](#43-what-a-body-may-touch)) |
| a scatter with two lanes on one element | undefined | cannot be written |
| an access out of bounds | undefined | the scalar loop's abort |
| float results | FMA and fast-math by option | the scalar loop's bits |
| lane-level operations in the source (`programIndex`, `reduce_add`, `foreach_active`, `cif`) | yes | none: a body has no meaning but the loop's |
| integers | 32 bits by default | 64 bits by default, narrowed by the program |

### 4.12 The lane layer and instruction sets

The lowered body is C over a small vocabulary in the runtime (66
operations in 740 lines after stage 2), every operation spelled
`gs_v<op>(T, U, args)` with `T` the element type and `U` the loop's lane
unit, every type `GS_V(T, U)`, a mask `GS_VM(U)` and the lane count
`GS_VW(U)`. A type is a macro call and never a name of its own, because
the emitter's declarations are hoisted to the top of the C function,
outside the `#if` the vector loop sits in. One text therefore serves each
instruction set and each of two implementations:

* **clang and gcc: GCC's vector extensions** ([gcc-vec]). A vector type of
  any element type and lane count, operators for arithmetic and compares,
  `__builtin_convertvector` between element types. One generic definition
  per operation, and a vector wider than the target's registers (8 lanes of
  `i64` under AVX2) is the C compiler's to split. This implementation is
  also arm64's and wasm's, without a line of its own. The one operation
  whose spelling follows the register width is the select. As an
  OpenCL-style `?:` it is one blend at 256 bits, where clang makes a blend
  of the bit operations only if it can see every lane of the mask to be
  all ones or zero, which it cannot of a mask a loop carries; at 512 bits
  the bit operations are one ternary-logic instruction and the `?:` costs
  a mask register; SSE2 has no blend at all (a Mandelbrot row: 20.9
  against 23.9 ms, 12.5 against 16.5, 44.4 against 51.5). gcc 13 needed
  its own spelling of three operations to reach clang's code: compares of
  a vector wider than a register, which it otherwise does lane by lane in
  scalar code, the any-lane test and the select (`bench/spmd/GCC.md`).
  With those it is level with clang where every number is as wide as the
  unit. Where widths mix it is not, because it keeps a vector wider than a
  register in memory, and where elements or values are structs its code
  for this layer is 2 to 16 times slower than clang's at AVX2 (volume 2.0,
  the ambient-occlusion kernel 2.8, particles 4.1, rayhit 16), slower than
  its own scalar loop on the last two. On x86 the intrinsics below are its
  remedy.
* **MSVC, and gcc on x86-64: intrinsics.** MSVC has neither vector
  extensions nor statement expressions, so each operation is a function
  per type, unit and level, a vector wider than a register a struct of
  registers, and a mask a mask register under AVX-512: 67 operations at 10
  types, 4 units and 3 levels, written by a generator of 2,100 lines
  (`scripts/gen_spmd_intrin.py`) into a header of 49,000, of which a
  program gets the units its loops use (a unit-32 program 535 KB, 10 to 30
  ms of MSVC's time). The same header under clang (`-DGS_SPMD_INTRIN=1`)
  is how the two implementations are compared operation by operation
  (`test/spmd_layer.py`), and it is gcc's default on x86-64, where it
  closes the gap above: gcc is within 20% of clang on every kernel but one
  ([4.13](#413-measured-a-lowered-body-against-ispc)). A struct element's fields are loaded and stored a lane at a
  time in registers; the gather and scatter instructions measured slower
  for that.
* **TinyCC, and `-DGS_SPMD=0`: none.** The scalar loop is the loop.

The lane count is the level's: 4, 8 or 16 lanes of unit 32 at SSE2, AVX2
and AVX-512. A `simd fn` already emits its body's text once per level under
a target attribute, redefining a macro between the copies for `mul_add`
(implementation.md §6.13); the lane count is one more macro redefined
there (`GS_VBITS`, built in stage 1). So a `simd for` inside a `simd fn` gets the widest lanes the machine
has for one dispatch per call, where one in a plain `fn` at first got the
translation unit's baseline: the Mandelbrot kernel built by clang with no
instruction-set flag took 51.0 ms as a plain `fn` and 12.8 ms as a
`simd fn`, the AVX-512 version picked at run time.

**Versions for every function with a `simd for`** (decided December 20
2026). The baseline is where the lowering pays least ([4.13](#413-measured-a-lowered-body-against-ispc)), and a
`simd for` says the loop's speed matters, so the loop gives the function
it is in its versions unasked: a language rule (spec §11.3), not an
optimization a program has to know about. The function is the C function
the loop's code ends up in, which is known as the body is emitted: the
caller where the inliner moved the loop, and the outlined body of a
`par for` around it, which is what closed the one case `simd fn` could not
reach (a `simd for` nested in a `par for`: 4.0 ms before, 0.9 ms after, on
the same Mandelbrot with its rows on threads). The price is code size, the
function once per version, and it is the price a `simd fn` already had.
What narrows it is a build option, `--simd`, whose levels are the
runtime's: one level alone (`--simd avx2`, `--simd native`) builds the
whole program for it with no versions and no dispatch, for a target that
is known; a level with `+` (`--simd avx2+`) raises the baseline and keeps
the versions above it; the C compiler gets the matching flags, and the
program refuses to start on a CPU below its baseline. clang and gcc build
the versions through target attributes. MSVC has none but accepts AVX2 and
AVX-512 intrinsics in any function, so under it a version is wider only in
its lowered loops, and only a function with a lowered loop has versions.
Under MSVC this default is also what found the third of its miscompiles in
the layer's path ([4.14](#414-what-the-fuzzer-found-in-the-c-compilers)), in code that builds for one instruction set
never reach.

Vectors appear only as locals of the function the loop is in and inside
macro expansions, never as parameters or results, for the reason
implementation.md §6.14 gives: code built for one instruction set must not
hand a wide vector to code built for another.

### 4.13 Measured: a lowered body against ISPC

`bench/spmd/hand` holds a Mandelbrot row loop three ways: the scalar C the
compiler emits today, with and without the pragma; the body lowered by
hand exactly as [4.11](#411-the-lane-lowering-a-body-compiled-to-lanes-and-masks)
prescribes, masks kept mechanically and nothing tuned, over a prototype of
the lane layer in both implementations; and ISPC 1.32's code for the same
kernel, built with `--opt=disable-fma`. A 1021x768 image (a width no lane
count divides, so the scalar remainder runs too), 256 iterations, best of
15, on a Ryzen 9 9950X3D. Times in ms, with the speedup over the scalar
loop of the same build:

| Build | scalar | pragma | lowered, `i32` count | ISPC, `i32` | lowered, `i64` count | ISPC, `i64` |
|---|---|---|---|---|---|---|
| MSVC 19.51, `/arch:AVX2`, 8 lanes | 89.2 | 89.1 (1.00x) | 20.7 (4.32x) | | 28.9 (3.00x) | |
| clang 22, SSE2, 4 lanes | 83.9 | 84.1 (1.00x) | 44.5 (1.88x) | 54.5 (1.54x) | 73.5 (1.18x) | 64.4 (1.34x) |
| clang 22, AVX2, 8 lanes | 86.0 | 87.8 (0.98x) | 24.7 (3.48x) | 20.9 (4.13x) | 34.9 (2.51x) | 29.9 (2.92x) |
| clang 22, AVX-512, 16 lanes | 91.1 | 95.9 (0.95x) | 13.8 (6.62x) | 14.4 (6.34x) | 19.7 (4.58x) | 15.9 (5.70x) |

Every lowered result and every one of ISPC's is the scalar loop's, bit for
bit. What the table says:

* The assertion does nothing for a body with a data-dependent loop in it,
  under either compiler at any level.
* A mechanical lowering is within 20% of ISPC at AVX2 and level with it at
  SSE2 and AVX-512, without one tuned line. The speedup stays under the
  lane count for both, because the lanes of a vector iterate until its
  slowest pixel escapes.
* MSVC, given intrinsics, makes code as fast as ISPC's.
* A 64-bit count costs 1.4 times the time at AVX2, and more at SSE2; ISPC
  pays 1.1 to 1.4 times for it.

**The compiler's own output.** The same comparison with the compiler in
place of the hand, over the eleven kernels of `bench/spmd` (its README
says what each exercises; `RESULTS.md` there has every row, the scalar
loops, and gcc's builds). Lowered-loop time in ms at SSE2, AVX2 and
AVX-512, the best of three interleaved runs of 15 on one CPU:

| Kernel | Goose, clang 22 | ISPC 1.32 | Goose, MSVC 19.51 |
|---|---|---|---|
| Mandelbrot, `i32` count | 48.6, 21.1, 12.7 | 54.0, 21.2, 13.3 | 48.6, 21.1, 17.4 |
| Mandelbrot, `i64` count | 48.6, 21.2, 12.8 | 65.9, 29.0, 16.1 | 48.8, 21.1, 17.5 |
| Mandelbrot, bound read at run time | 45.1, 21.4, 12.7 |  | 48.9, 21.1, 17.5 |
| branchy: short `if`/`else` arms in a `while` | 66.3, 27.9, 23.7 | 94.3, 52.5, 39.2 | 87.4, 34.9, 26.7 |
| stencil: straight-line | 54.8, 34.2, 23.7 | 45.6, 28.1, 19.9 | 54.5, 34.3, 24.2 |
| ambient occlusion: `float3` values, `sqrt`, nested loops | 51.7, 26.8, 16.6 | 53.1, 32.0, 15.3 | 66.5, 32.3, 17.1 |
| volume: a ray marched through a grid, `i64` voxel coordinates | 72.7, 38.6, 26.5 | 44.9, 29.3, 21.3 | 249.9, 93.5, 47.4 |
| options: Black-Scholes, a binomial tree in a body-local array | 28.1, 14.3, 7.3 | 28.0, 14.4, 7.1 | 28.1, 14.1, 7.4 |
| noise: chained lookups in a `const` table | 17.6, 10.9, 9.4 | 17.9, 9.5, 7.8 | 86.6, 17.3, 15.1 |
| particles: an array of structs updated in place | 40.1, 29.1, 31.9 | 31.0, 52.8, 67.5 | 45.7, 32.6, 35.5 |
| rayhit: ray tests over arrays of structs | 58.3, 20.0, 12.2 | 39.9, 30.0, 16.3 | 54.3, 19.4, 11.9 |

Every checksum is the scalar loop's and ISPC's. What the table says:

* At AVX2 under clang, seven of the ten kernels with an ISPC version run
  at ISPC's speed or better. Four are well ahead of it: branchy (1.88
  times ISPC's speed) by the `if` forms of [4.11](#411-the-lane-lowering-a-body-compiled-to-lanes-and-masks), which do not branch
  where ISPC tests "any lane?" and mispredicts; particles (1.81) and
  rayhit (1.50) by the element as a variable of the lanes, where ISPC
  gathers and scatters each field; and the Mandelbrot with an `i64` count
  (1.37), which costs ISPC a third and Goose nothing since [4.15](#415-sixty-four-bit-integers-in-lanes).
* Three are behind. The volume kernel (76% at AVX2) casts floats to `i64`
  voxel coordinates, which have no bound and stay in two registers; the
  report names the three lines, and with `as i32` on them the lowered loop
  takes two thirds of the time (65.8 to 43.0 ms at AVX2 in one sitting).
  The noise kernel (87%) has one such cast. The stencil (82%) is
  straight-line code, which clang vectorizes from the scalar loop as well
  as the lowering does.
* Over the scalar loop of the same build, clang's lowered loop is 1.2 to
  4.5 times faster at AVX2 and up to 7.2 at AVX-512, the stencil aside. At
  SSE2, four lanes with neither a blend nor a gather instruction, it is
  between 0.6 and 2.4 times, and under 1 on branchy, rayhit and particles.
* MSVC over the intrinsics is level with clang on the Mandelbrots below
  AVX-512, the stencil, options and rayhit, and within 1.3 times on
  branchy and the ambient-occlusion kernel. On volume and noise it is 2.4
  and 1.6 times slower at AVX2, and it is slower than its own scalar loop
  on volume at SSE2 and on particles at every level; clang over the same
  intrinsics is not, so the cause is MSVC's code for them. At AVX-512 its
  Mandelbrot is 1.37 times slower than clang's, and clang's own over the
  intrinsics is too (1.46), so that one is the layer's.
* gcc 13 over the intrinsics is within 20% of clang on every kernel but
  volume below AVX-512 (1.4 to 1.7 times) and branchy at SSE2 (1.3). It
  does not vectorize the scalar stencil, options or noise itself, so there
  the lowering is worth 1.6 to 16 times.
* Bounds-check elimination now follows `ix &= 255` and knows the contents
  of a `const` table ([4.15](#415-sixty-four-bit-integers-in-lanes)), so the noise kernel's 24 checks per sample
  are gone from both loops, and its scalar loop under clang went from
  about 125 ms to 30.

### 4.14 What the fuzzer found in the C compilers

`test/spmd_fuzz.py` builds each generated program seven ways with clang
(the scalar loop unoptimized and at `/O2` for three levels, the lowered
loop at the three levels), and the same ways with MSVC or gcc when asked,
and compares the output bit for bit. No difference has come from the
lowering. The ones found came from the C compilers; each has an entry in
`test/cc_bugs/README.md` with its reproducer, and the code that exists for
one carries a comment the suite checks against that index, so that none is
simplified away by accident:

* **clang's vectorizer miscompiles a loop shape.** An integer `/` or `%`
  whose operands are the same in every iteration, under a condition,
  feeding a load; in Goose, `a[k % a.len]` read by some iterations. clang
  20 and 22 compute the quotient only if the first lane takes the branch,
  and the other lanes then read through a register nothing wrote: a crash
  or a wrong result with `vectorize(assume_safety)` at SSE2, AVX2 and
  AVX-512, and a wrong result with no pragma at all at AVX-512. A divisor
  known to be nonzero does not avoid it, and a division, a signed and an
  unsigned remainder all show it. About one generated program in 150
  does. `test/cc_bugs/clang_uniform_division.c` is the loop in 20
  lines of C; MSVC, gcc 13, TinyCC and unoptimized builds compile it
  right. It reaches Goose two ways: a `simd for` the lane lowering
  declines keeps the pragma, and at AVX-512 any loop clang chooses to
  vectorize is exposed, a `simd fn`'s version included, with no `simd for`
  in sight. A lowered loop is not: its vectors are written out, and the
  scalar loop after it is marked not to be vectorized. The fault is in
  clang 17 through 23 and trunk (12 to 16 are right; 4 to 11 crash on the
  same loop from an older one), and LLVM had no report of it:
  [llvm/llvm-project#254564](https://github.com/llvm/llvm-project/issues/254564)
  is one now (its text is `test/cc_bugs/clang_uniform_division_report.md`),
  with the cause (the division is placed per lane under that lane's mask,
  and the address made from it reads lane 0's copy). Goose's remedy is `GS_DIVQ`: under those
  clangs the result of a division by a divisor that is not a literal
  passes an empty `asm`, which the vectorizer will not vectorize, so a
  loop that still divides inside stays scalar (11 of the corpus's 395
  vectorized loops) and one whose division is hoisted is untouched.
* **MSVC 19.51 takes a sign from the wrong bit.** `(k << 5) < 0` on an
  `i8` or an `i16`, in C `(int8_t)((uint64_t)k << 5) < 0`, is compiled at
  `/O1` and `/O2` as `k < 0`. This is plain scalar code; two generated
  programs in several thousand had it. 19.44, 19.50 and the 19.52 preview
  are right. `/d2ssa-patterns-cmp-` turns the responsible pass off and is
  passed to that version beside the switch it needed before
  (`src/toolchain.h`; `test/cc_bugs/msvc_shift_sign_report.md`).
  With that pass off, 19.51 at `/arch:AVX2` takes over half an hour to
  compile one lowered loop in a thousand (nested loops with breaks, which
  lower to many mask tests) that takes it a second otherwise, so a third
  switch, `/d2ssa-loop-iv-multi-exit-`, goes with the second. Timed over
  the kernels it changes no lowered loop and one scalar loop, by 5%.
* **MSVC since 19.50 forwards a store past a narrower one.** A struct
  of two SSE registers stored to an array, one element written and the
  array loaded again returns stale lanes at `/O2`, in the 19.52 preview
  too. Only vector code has the shape, and the intrinsics layer sets a
  lane by a blend instead (`test/cc_bugs/msvc_lane_store_report.md`).
* **MSVC folds a vector addition of zero.** `_mm_add_pd(0.0, x)` becomes
  `x` at `/O1` and `/O2`, also under `/fp:strict`, at every width and in
  every version from 19.14 to the 19.52 preview, which makes `0.0 + -0.0`
  a negative zero where its own scalar code and every other build give a
  positive one. A lowered loop met it where one operand of a float `+` was
  a zero the C compiler could see: two generated programs in a thousand.
  No switch stops it, so the layer in intrinsics builds a float splat as
  an integer broadcast of the scalar, which MSVC does not take for a
  constant, and the addition is computed. A literal that is not zero has
  no need of that and stays a plain constant (`gs_vconst`); what is
  spelled the other way is a zero, and any value Goose passes by name,
  since the C compiler may know that one to be zero. The kernels run as
  before with it but for one: under MSVC at AVX-512 the volume
  kernel takes 47 ms where it took 37, because the compiler then emits a
  block of the lookup's index arithmetic four times (5,389 instructions in
  the kernel against 4,585) once fifteen splats of a `const` struct's
  fields are no longer constants to it. Passing what Goose knows to be
  constant by value would avoid that and is not built. MSVC's own
  vectorizer makes the same fold in a scalar loop that calls its vector
  math library, as in `fmod(0.0 + sqrt(x), 7.5)` at `/arch:AVX2`, which
  nothing in Goose's C prevents (`test/cc_bugs/msvc_add_zero_report.md`).
* **MSVC clears the upper half of a returned vector.** Not the fuzzer's
  find: it showed in two fixtures on the day every function with a
  `simd for` got versions, which under MSVC are AVX2 and AVX-512 code in a
  unit built for SSE2. There cl 19.44 and 19.51 end a function that is not
  inlined, returns a 256-bit vector and calls something with a
  `vzeroupper` after the result is in `ymm0`, and the caller gets four
  lanes of eight; with `/arch:AVX2` they emit no `vzeroupper`, which is why
  every build for one instruction set had passed. The 19.52 preview is
  right. The layer's lane-by-lane functions now hand such a vector back
  through a pointer (`test/cc_bugs/msvc_vzeroupper_return.c`), and the
  suite builds every `spmd_*` fixture the default way as well as for each
  instruction set.
* **Which NaN.** clang changes a NaN's sign or payload between an
  unoptimized and an optimized build of plain scalar code (7 generated
  programs in 1,000). Neither IEEE 754 nor C fixes which NaN an operation
  returns, so no lowering can promise it, the scalar one included.

### 4.15 Sixty-four-bit integers in lanes

Goose's integer is 64 bits wide and a kernel's floats are mostly 32, so a
lowered loop of unit 32 holds each of its integers in two registers,
compares them into masks of the wrong width, and converts them to floats
the slow way. ISPC does not have the problem because it does not have the
integer: its `int` is 32 bits, and so is its addressing unless a program
is built with `--addressing=64`, which is a limit of 4 GB on what a loop
may index, chosen per compilation. Goose should not take that limit on,
and does not need it.

**What costs and what does not.** The loop's index costs nothing at 64
bits: it is linear ([4.11](#411-the-lane-lowering-a-body-compiled-to-lanes-and-masks)), one scalar, and `a[i]` or `a[i + u]` over an
array of any size is one vector load. What costs is an integer that
differs between lanes: a counter (`var k = 0`, incremented while a lane
runs), an index computed from data (`table[h]`), a coordinate cast from a
float (`floor(x) as i64`). Measured before any narrowing ([4.13](#413-measured-a-lowered-body-against-ispc)): the Mandelbrot row with an
`i64` count took 1.4 times as long as with an `i32` count at AVX2 and 1.6
times at AVX-512; the noise kernel, whose lookups chain through computed
`i64` indices, ran at 67% of ISPC's speed; the volume kernel, with `i64`
voxel coordinates, at 62 to 85%, as it still does.

**Narrowing by proof.** A varying integer that is proven to fit 32 bits is
computed in 32-bit lanes. Nothing wraps, so the bits are those of the
64-bit computation, and the type the programmer wrote keeps its meaning.
The proof has three sources:

1. *Ranges the compiler derives.* Literals, `&` and `%` by a constant, the
   element type of what was loaded and the contents of a `const` table,
   the bound of a loop's guard (`while k < 256`), the arms of a `min`,
   `max` or `clamp`. BCE has an interval domain for this already and is
   where it belongs, because the same interval removes a bounds check, in
   the scalar loop too. Of the noise kernel's 24 gather checks, BCE keeps
   8 today only because `ix &= 255` on a `var` loses the interval that
   `let i = x & 255` keeps, and 16 because a `const` table's contents are
   not a range.
2. *What the program states.* An `assert` before the loop, a typed local
   (`var k: i32`), and above all an index type: `u32 in a` (reference §15)
   is an index width chosen by the programmer with its proof attached,
   which is the language's existing answer to "say how wide an index is".
3. *A test at the loop's entry*, where the bound is a uniform value known
   only at run time: an iteration limit passed as a parameter, a slice's
   length. The loop is emitted under the assumption that the bound lies
   within 2^30, the assumption is tested once before the vector loop, and
   the 64-bit vector loop takes over where it fails. Nothing is limited: a
   bound past that is merely not narrowed. (Built for iteration bounds and
   other uniform values; a slice's length is not yet an assumption.)

**What narrowing cannot do.** A value with no bound stays 64 bits wide: a
float cast to `i64` and used at its full width. There the cast is where
the programmer chose the width, `as i32` is the remedy, and the report
names the line. A cast that is only ever clamped or masked into a small
range could be converted in 32-bit lanes with the same result for every
input; that is a pattern to recognize later.

**As built.** BCE is the one source of intervals: it keeps one through a
compound assignment, takes a `const` table's contents as the range of a
load from it, knows that `k < n` leaves room for `k + 1` whatever the
64-bit `n` holds, and records the interval of every 64-bit integer a
`simd for` body computes. The emitter computes a value that fits in
32-bit lanes: from the low halves of its operands for `+`, `-`, `*`, the
bit operations, a shift left by a literal and a remainder by a power of
two, and from operands that fit themselves for a compare, a shift right,
a quotient and any other remainder. A variable is stored narrow for each
stretch of its life in which every write fits. Where a bound is a value
known only at run time, the loop is emitted for the case that it lies
within 2^30, behind one test at its entry, and the same loop in 64-bit
lanes follows for the case that it does not. An index type used as a
value is lowered at its own width with no check. The report names what
was narrowed behind a test, and what stayed wide and why:

```
mandelbrot_bound.goose:22: simd for: 32-bit lanes for `k`: bounded by `maxiter`, unknown here: tested at entry
volume.goose:162: simd for: 64-bit lanes (line 93): a float cast to i64 has no bound: `as i32` keeps it in one register
```

The Mandelbrot with an `i64` count, and the one whose bound is read at run
time, now run at the speed of the one with an `i32` count at every level
under every compiler, which is 1.3 times ISPC's speed for the same kernel
([4.13](#413-measured-a-lowered-body-against-ispc)). The noise kernel has no bounds check left in either loop and
runs level with ISPC at SSE2 and at 83 to 87% of it above; its
scalar loop is some four times faster than it was. An A/B over 1,248
programs has 24 checks more removed and none fewer. What is left of the
64-bit cost: a float cast to `i64` used at its full width (the volume
kernel, 76% of ISPC until its three casts say `i32`), 64-bit elements
read from memory, values that need all 32 bits unsigned, and binders of an
index type.

## 5. The query engine's phases, written out

The issue's workload: scan and filter columns in place into per-worker
outputs; partition build rows and build P disjoint partitions of a hash
table; probe the table as a shared read-only slice from all workers while
writing matches into disjoint output runs; merge per-worker aggregation
states. Each phase in the proposed syntax (the sequential stand-ins of
these, with `par` and `simd` dropped and `chunk` as a function, compile
and run on today's compiler).

**Scan and filter**, stackless, structural. Each iteration reads its chunk
of the column, writes survivors into the same chunk of the output, and
reports how many:

```goose
let P = 8;

fn filter(vals: const i64[:], keep: i64[:], counts: i64[:], threshold: i64) {
    assert(keep.len == vals.len && counts.len == P);
    par for k in P {
        let src = vals.chunk(k, P);             // a const view: R1
        let dst = keep.chunk(k, P);             // this iteration's run of keep: R2
        var n = 0;
        for v in src { if v > threshold { dst[n] = v; n++; } }
        counts[k] = n;                          // one element per iteration: R2
    }
}
```

`dst[n]` keeps its bounds check unless the prover relates `n` to
`src.len` (it is at most the index of `v`), which is a kept check inside
a child: allowed by [4.7](#47-aborts), and the usual `checkfree` work
removes it.

**Probe**, stackless, structural, with a shared table. The table is read
by every iteration at once and written by none:

```goose
struct Slot { key: i64, val: i64 }

fn probe(keys: const i64[:], table: const Slot[:], out: i64[:], found: i64[:]) {
    assert(out.len == keys.len && found.len == P && table.len > 0);
    par for k in P {
        let ks = keys.chunk(k, P);
        let os = out.chunk(k, P);
        var n = 0;
        for key in ks {
            var h = hash(key) as i64 % table.len;
            while table[h].key != 0 && table[h].key != key { h = (h + 1) % table.len; }
            if table[h].key == key { os[n] = table[h].val; n++; }
        }
        found[k] = n;
    }
}
```

**Partitioned build**, stackless, structural with runtime bounds. The
partitions of one table are disjoint runs given by an offsets array; each
iteration fills its own:

```goose
fn build(rows: const i64[:], table: Slot[:], bounds: const i64[:]) {
    par for k in bounds.len - 1 {
        let mine = table.chunk_at(bounds, k);   // bounds checked monotone and in range once, at the fork
        let cap = mine.len;
        for r in rows {
            if partition_of(r, bounds.len - 1) != k { continue; }
            var h = (hash(r) as i64) % cap;
            while mine[h].key != 0 { h = (h + 1) % cap; }
            mine[h] = Slot { key: r, val: r };
        }
    }
}
```

**A stackful build**, a child program: a local table per iteration, for a
group-by whose per-partition size is not known in advance. The body
declares a growable, so it runs on threads with a stack block each, and
reports a fixed-size summary per iteration:

```goose
fn count_distinct(rows: const i64[:], bits: i64, found: distinct i64[:]) {
    par for k in P {
        let mine = rows.chunk(k, P);
        var table: Slot[>..] = [];              // a nonfixed local: this is a child program
        table.resize(1 << bits, Slot { key: 0, val: 0 });
        for r in mine {
            var h = (hash(r) as i64) & ((1 << bits) - 1);
            while table[h].key != 0 && table[h].key != r { h = (h + 1) & ((1 << bits) - 1); }
            table[h] = Slot { key: r, val: r };
        }
        var n = 0;
        for s in table { if s.key != 0 { n++; } }
        found[k] = n;
    }
}
```

**Merge**, a reduction and per-iteration partials. The count is an integer
reduction; the float sum goes through partials so that its order is the
program's:

```goose
fn totals(a: const f64[:], b: const f64[:], partial: f64[:]) -> i64 {
    assert(a.len == b.len && partial.len == P);
    var nonzero = 0;                            // an integer reduction: exact in any order
    par for k in P {
        let xs = a.chunk(k, P);
        let ys = b.chunk(k, P);
        var acc = 0.0;
        for i in xs.len { acc += xs[i] * ys[i]; if xs[i] != 0.0 { nonzero++; } }
        partial[k] = acc;                       // the float sum comes back per chunk
    }
    return nonzero;                             // sum(partial) is the caller's, in its order
}
```

**Two levels**, the blur of `samples/22_image_filters.goose`: rows on
threads, pixels on lanes. The row slice of `dst` is owned by the proven
rule (rows are disjoint for distinct `y`), the inner `simd for` is the
lane loop, and nothing else is written:

```goose
fn blur(src: const u8[:], dst: u8[:]) {
    assert(src.len == W * H && dst.len == W * H);
    par for y in 1..H - 1 {                     // threads: chunks of rows
        let a = src[(y - 1) * W..y * W];
        let b = src[y * W..(y + 1) * W];
        let c = src[(y + 1) * W..(y + 2) * W];
        let d = dst[y * W..(y + 1) * W];        // proven: rows of dst are disjoint per y
        assert(a.len == W && b.len == W && c.len == W && d.len == W);
        simd for x in 1..W - 1 {                // lanes, on the child's thread
            let s = a[x - 1] as u16 + a[x] + a[x + 1]
                  + b[x - 1] + b[x] + b[x + 1]
                  + c[x - 1] + c[x] + c[x + 1];
            d[x] = (s / 9) as! u8;
        }
    }
}
```

Without the proven rule, the same kernel is written structurally with
`dst.chunk(k, P)` over row bands and a sequential row loop inside, which
is the form the issue's prototype used; the inner `simd for` is unchanged.

## 6. Options side by side

| Option | What it is | Gain | Pain | Verdict |
|---|---|---|---|---|
| A. `par for` with structural ownership, stackless bodies, a static pool | [4.1](#41-one-construct-two-levels)-[4.4](#44-disjoint-writes-structural-first-proven-second) without the prover, [4.5](#45-stackless-and-stackful-bodies)'s first half, [4.9](#49-the-runtime) | the issue's every phase, no copies, 10 µs forks; the core count on partitioned work | ~1,500 lines; three builtins; one keyword | **v1** |
| B. Child programs (stackful bodies) | [4.5](#45-stackless-and-stackful-bodies)'s second half | growable scratch per iteration; the issue's point 4 | a third program kind in codegen; stack blocks per pool thread; the budget cap | **v2**, when A's "size the output from the input" idiom proves insufficient |
| C. Proven disjointness | the two-iteration judgement | stencils and strided writes without restructuring; the reviewer's "parallel because proven" | ~1,000 lines of prover and diagnostics; `distinct` from llm_frontier §4.1 | **v3**, after `requires`/`abortfree` per llm_frontier §7 |
| D. `simd for`, and `par simd for` as the two together | the independence assertion, then the lane lowering of [4.11](#411-the-lane-lowering-a-body-compiled-to-lanes-and-masks) | the MSVC blur gap at once; by hand 3.5-6.6x on a kernel with control flow, level with ISPC ([4.13](#413-measured-a-lowered-body-against-ispc)) | assertion: ~50 lines, built; lane lowering: a second emitter in codegen and a lane layer in the runtime | assertion in v1; the lane lowering next, in the stages of [7.1](#71-the-lane-lowering-in-stages) |
| I. Vector types in the language (`f32x8`, masks, `select`) in place of the lane lowering | Zig's `@Vector`, Rust's `std::simd`: the programmer writes the lanes | predictable code; shuffles and byte tricks, which no loop body expresses | the width, the masks, the tail and the scalar twin of every kernel are the programmer's, and nothing checks the twin computes the same | not instead: the fallback if 7.1 fails; later, beside it, for library kernels, over the same lane layer |
| E. Pooled `thread_fn` workers given borrowed `const` views, joined by `thread_wait` in the same scope (the issue's literal shape) | today's workers, with reference parameters allowed when every id is waited before the scope ends | no new construct | ids are runtime values flowing through arrays and loops; the checker cannot see the join; the scope would have to become a construct, at which point it is A with worse syntax | rejected; Rust's RFC 3151 made the same choice, "relying on closures rather than guards" ([rfc-3151]) |
| F. A statement form, `par { f(a); g(b); }`, each statement a child (ISPC's `launch`/`sync`, Cilk's `spawn`/`sync`, ParaSail's `\|\|`) | heterogeneous children | pipelines with unlike stages | same rules as A (each statement a body with R1-R5); a second syntax | later, as sugar over A's rules when a program needs it |
| G. Work-stealing tasks | TBB, Cilk, rayon | nested and irregular parallelism balanced automatically | a deque per thread, nondeterministic block-to-thread mapping, no gain on static kernels | not in v1; the atomic-counter block mode of [4.9](#49-the-runtime) covers uneven rows |
| H. Copy-free `qput` of views (a "borrow" message type) | a queue message holding a `const T[:]` with a runtime count of outstanding views | keeps the share-nothing model's surface | a runtime lifetime (refcount) in a language with none; the sender cannot shrink until the count drops, which no rule today expresses | rejected |

## 7. Recommendation and order

1. **The chunking builtins** (`chunk`, `chunk_at`) in the standard
   library, with tests, as ordinary slicing. Useful today; they are the
   vocabulary of everything after.
2. **The effect summary** of [2.7](#27-what-the-checker-knows-about-effects-today),
   shared with llm_frontier's `pure`: one pass over the call graph that
   records global writes, queue and thread builtins, output, non-`pure`
   externs. Measurable by itself through `goose claims` or a flag.
3. **`par for`, option A**: the keyword, R1 to R5 with structural R2, the
   outlining, the pool, `GOOSE_THREADS`, the sequential fallback for
   TinyCC and wasm, the spec section. Fixtures per rule in
   `test/errors_tc`, and a differential run of every `par for` program at
   `GOOSE_THREADS=1` and at the core count, which must print the same
   bytes. Measure the issue's two workloads (reconstructed in `bench/`),
   `samples/22_image_filters.goose`, `samples/23_mandelbrot_threads.goose`
   rewritten without queues, and the `blur`, `particles` and `scene` rows.
4. **`simd for`** with the independence assertion (option D's first half)
   and `restrict` from distinct roots, measured on the MSVC `blur` row;
   `par simd for` is then the two lowerings on one loop.

   **Then the lane lowering** of `simd for`
   ([4.11](#411-the-lane-lowering-a-body-compiled-to-lanes-and-masks)), in
   the stages of [7.1](#71-the-lane-lowering-in-stages). It comes before
   the steps below because the design of this one stands on it: if lanes
   could not be made by the compiler, `simd` would be the wrong word to
   have put on a loop.
5. **Child programs** (option B) when a program needs per-iteration
   growables: the third program kind, the kept stack blocks, the cap.
6. **Proven disjointness** (option C) after `requires` and `abortfree`
   exist, so that its diagnostics can name the fact that was missing; a
   `--par-test` report over the benchmark corpus first, to see which loops
   would qualify, as llm_frontier §7 step 6 proposes.
7. **The GPU** as llm_frontier §4.5 lays out, as one more backend for the
   body shape the checker admits and the lane lowering classifies.

Step 3 is where the issue's workload runs at memory bandwidth across
cores; steps 1 and 2 are small and independent and can land at any time.
Steps 1 to 4 are built on `rfc-par-for`.

### 7.1 The lane lowering in stages

The question the stages answer, in the order of what would change the
design soonest: whether a compiler rule can produce what
[4.13](#413-measured-a-lowered-body-against-ispc) wrote by hand, over the
control flow that real kernels have, at a size Goose can carry. Each stage
ends in kernels that run and in a number.

| Stage | What is lowered | Done when |
|---|---|---|
| 0 | by hand: one kernel, and the lane layer's vocabulary in both implementations | done ([4.13](#413-measured-a-lowered-body-against-ispc)) |
| 1 | the emitter's core. Shapes; `let` and `var`, assignment, `if` and `else` as a statement and as a value, `while`, `loop`, inner `for` loops, `break` and `continue`, `&&` and `\|\|`; arithmetic, compares, casts and integer division over the number types; inlined calls and their `return`s; reads and writes at a linear index, with their checks; the range, count and sequence forms of the loop; the scalar loop for the remainder; the lane count per `simd fn` version; the vector-extension layer; the report | done: Mandelbrot, a branchy per-element kernel and a stencil compile from Goose source to the hand-written shape and leave the scalar loop's bits, and Mandelbrot runs within 10% of the hand-lowered C ([4.13](#413-measured-a-lowered-body-against-ispc)). An emitter of 1,865 lines, a layer of 394, 8 fixtures built with the layer off and on at three levels |
| 2 | what kernels are made of. Struct values and body-local arrays; `sqrt` and its kind as lane operations, other pure externs per lane; gathers; elements that are structs, and their fields (`for &p in ps`); references to body locals; a statement with no vector form lane by lane | done: ISPC's own example kernels, ported as a Goose programmer would write them (an ambient-occlusion renderer, a ray marcher through a volume, option pricing, a noise function), and a particle update and a ray test over arrays of structs, are lowered as written, leave the scalar loop's bits and ISPC's, and at AVX2 run at ISPC's speed or better but for the volume and noise kernels, three of the six well ahead of it ([4.13](#413-measured-a-lowered-body-against-ispc)). The emitter is 3,700 lines and the layer 740, with 18 fixtures and a fuzzer grammar of which 92% is lowered |
| 2b | 64-bit integers ([4.15](#415-sixty-four-bit-integers-in-lanes)). A varying integer proven to fit 32 bits computed in 32-bit lanes, the proof from BCE's intervals, from what the program states and from a test at the loop's entry; gather checks the intervals make unnecessary removed; index types lowered as values | done: the Mandelbrot with an `i64` count, and with a bound read at run time, at the speed of the one with an `i32` count; the noise kernel as written at 87% of ISPC at AVX2 and 83% of it at AVX-512 ([4.13](#413-measured-a-lowered-body-against-ispc)). The emitter is 3,900 lines, and BCE gained 470 |
| 3 | the layer in intrinsics, for MSVC and for gcc on x86-64 | done: generated, every operation at every type, unit and level, compared operation by operation with the vector extensions; MSVC's and gcc's rows are in `bench/spmd/RESULTS.md`. MSVC at AVX2 is level with clang on six kernels and far behind on volume and noise |
| 4 | reach. Reductions in lanes (the reduce variable as a variable of the lanes, its 16 lanes per block already the spec's) | done: 41 loops that sum, count or take a minimum, against each C compiler's own vectors (`bench/spmd/REDUCTIONS.md`) |
| 4b | binders of index types (a binder as a function of the counter); a `match` that a jump leaves | |
| 4a | `par simd for`: the chunk a thread runs lowered as a `simd for` is, over a range at the range's own type and over a sequence, with the entry test and the scalar remainder per chunk | done: a kernel with a data-dependent `while` over 2^20 elements runs in 2.5 ms under clang and 3.2 under MSVC as a `par simd for`, where it took 14 and 15 with the lanes left to the C compiler and takes 33 and 43 as a `simd for`; eight lowered loops and an aborting one in fixtures, and the fuzzer's grammar in three programs of ten |
| 3b | versions for every function that holds a `simd for`, without `simd fn`, and `--simd` to narrow them ([4.12](#412-the-lane-layer-and-instruction-sets)) | done: a plain `fn` with a `simd for` runs the Mandelbrot kernel in 12.4 ms under clang and 17.0 under MSVC where the SSE2 build takes 48, and nested in a `par for` in 0.9 and 1.2 ms |
| 5 | an operation that loads a whole struct element, for MSVC; a `const`'s value passed to the layer as a literal ([4.14](#414-what-the-fuzzer-found-in-the-c-compilers)); mask registers end to end at AVX-512; a masked last vector in place of the scalar remainder; varying slices; transcendental functions written in Goose | |

What would count against the direction, and send the lane level toward
vector types (option I): a class of ordinary kernel bodies that stage 2
cannot lower for a reason of the language and not of effort (none is
known; the candidates were scatters, which ownership removes, and calls
with varying arguments, which inlining removes); lowered code far from
ISPC's on those kernels for a reason out of the compiler's reach (64-bit
integers and arrays of structs are the two to watch); or an emitter whose
size and fragility approach the rest of codegen's.

After the stages above none of the three has shown. No kernel body was
refused for a reason of the language: what the emitter declines today is a
`match` that a jump leaves, and what it runs lane by lane is a call of
several results. Arrays of structs turned out to be where Goose is ahead
of ISPC. 64-bit integers were where it was behind, by a third on the
worst kernel, and narrowing by proof took that away with no limit on
array sizes and no annotation ([4.15](#415-sixty-four-bit-integers-in-lanes)). The emitter is under a quarter of
the size of the rest of codegen (3,900 lines against 16,700). The
differential fuzzer has left no wrong result of the lowering standing
under clang: some 9,000 lowered loops agree with the scalar loop at three
levels, after the faults it found in new code were fixed (each stage had a
handful; the last was a remainder of an unsigned value done as a signed
one). What it found beside those is in [4.14](#414-what-the-fuzzer-found-in-the-c-compilers): four faults of the C
compilers themselves, the cost of a lowering that depends on them less
than the pragma did and still depends on them.

Vector types are not excluded by the lane lowering. The lane layer is
their implementation, in the runtime already, and a library kernel that
wants a shuffle or a byte trick (base64, hashing; llm_frontier.md §4.4's
option 1) has a different need from a loop body with branches in it. The
question is which of the two a Goose programmer meets first, and the plan
is that it is the loop.

## 8. Open questions

* **The lane unit.** The narrowest varying number sets the lane count,
  capped so that no value takes more than four registers: a byte loop with
  `i64` temporaries has a unit of 16. Whether the rule needs a cost model
  beyond the cap waits for a kernel that shows it.
* **The assertion under clang.** A loop the lane lowering declines keeps
  `vectorize(assume_safety)`, which overrides clang's cost model, does
  nothing for control flow, and puts the loop in reach of
  [4.14](#414-what-the-fuzzer-found-in-the-c-compilers)'s miscompile, which
  `GS_DIVQ` now keeps such a loop out of at the price of leaving it scalar.
  Without it clang vectorizes what it can prove on its own, and loses the
  loops only the assertion makes legal: those whose arrays it cannot tell
  apart, which the checker has. Facts that assert without forcing
  (`restrict` on roots the checker has shown distinct,
  [llm_frontier.md 4.1](llm_frontier.md#41-distinct-roots-as-restrict))
  are the alternative. Not decided.
* **Rules the ported kernels ran into** (`bench/spmd/BASELINE.md` has the
  messages). A write at a computed index of a captured array,
  `out[j * w + i]`, is not owned, so a 2D kernel takes a row slice first.
  Two slices of different element types count as possibly one storage
  unless one is `distinct`. A `let` global read in the body counts as
  possibly aliasing a parameter, where a `const` does not. And
  `binary::bits_of_f32` and its kind were not declared `pure`. The first
  is the ownership rule as designed. So is the third: `let` fixes what a
  name stands for and not its contents, so `f(TABLE)` hands a writable
  view of a `let` global to a parameter, and `distinct`, checked between
  the arguments of a call, says nothing of a global the body names; the
  message says to make the global `const` or a parameter. The second
  refuses programs that go wrong only where one slice is a `bytes_of` view
  of the other's storage, or one element type holds the other. The checker
  knows both: a byte view is part of a value's provenance and of a
  specialization's key (`Prov::byteview`, kept for the shrink rules of
  §5.1 and §5.2, which make the same argument from types), and
  `MayHoldValueOf` answers the second. Decided December 21 2026: types
  keep two parameters apart ([4.3](#43-what-a-body-may-touch)).
* **Versions by default: decided, yes** ([4.12](#412-the-lane-layer-and-instruction-sets)). What stays open
  beside it is whether `--simd` should also be a declaration in the
  program, for a program that knows its target, and whether a level
  between the three (AVX2 without FMA, AVX-512 without VL) is ever worth a
  name.
* **Arrays of structs.** Built as a load and a store per leaf field
  ([4.11](#411-the-lane-lowering-a-body-compiled-to-lanes-and-masks)), and faster than ISPC's gathers and scatters. Under MSVC the
  particle update is slower than its scalar loop at every level (0.66 to
  0.87 of its speed); an operation that
  loads all of an element's leaves at once, so that the layer can
  transpose registers, is the thing to try. [soa.md](soa.md)'s layout
  remains the answer for data that is hot by field.
* **The intrinsics layer's form.** MSVC accepts AVX2 and AVX-512
  intrinsics in a function of a translation unit built for SSE2, which is
  how its versions work; scalar float code in such a function is encoded
  without VEX, and mixing the two has a cost on Intel cores that is not
  measured. A generated header of 52,000 lines is the price of a compiler
  with neither vector types nor statement expressions; having the compiler
  emit only the operations a program uses is the alternative, and moves
  the generator into the compiler. Kept as it is for now (December 20
  2026): only a program with a lowered loop gets any of it, and of it only
  its lane units' sections, which the header's own head and the guide's
  last section account for.
* **A masked remainder.** The iterations a whole vector does not cover run
  the scalar loop, which doubles the body's code. One last vector under a
  mask of the lanes that exist would do instead, as ISPC does; it needs
  every operation to be safe under a mask at the top level, which the
  first stages do not otherwise need.
* **An unasked assertion on `par for`.** A `par for` body that would be
  admitted as `simd for` could get the independence assertion on its chunk
  loop without `simd` being written; the claim is the same. Left off so
  that a loop's lowering reads from its keywords
  ([4.2](#42-which-level-a-loop-gets)); the first measurement where the
  autovectorizer gives up on a `par for` chunk loop decides.
* **`print` in a body.** Excluded by R3 because the order of lines would
  depend on the schedule (lines never interleave, so the content would
  not). Allowing it under a documented "order unspecified" would help
  debugging at the cost of the "no meaning of its own" claim; the
  alternative is `GOOSE_THREADS=1`, where any `print` outside the body
  tells the story.
* **Growable results** of child programs: the `into out` form of
  [4.6](#46-results-reductions-determinism), one copy per result at the
  join, or nothing.
* **A pool per program instance** rather than per process, when several
  `thread_fn` workers fork at once. Per process oversubscribes; per
  instance multiplies threads. OpenMP disables nested parallelism by
  default; Goose's workers are not nested but sibling programs, which is
  the harder case, and a measurement on a thread-per-core server that also
  forks is the way to decide.
* **A pool under TinyCC.** The runtime object could own the pool, and the
  JIT's hosted per-thread area ([jit_threads.md](jit_threads.md)) now holds
  the thread-local state TinyCC cannot place, so that `goose run` also
  parallelizes. Sequential is correct and simpler; speed in the JIT is not
  what it is for.
* **Float reductions** with a fixed tree over a fixed chunk count, as
  llm_frontier §8 asks: deterministic on one machine, different from the
  sequential sum and between machines with different core counts. The
  answer here is no; partials are one line more.
* **`chunk` boundaries and cache lines**: round to 64 bytes for byte
  arrays, or leave it to the program.
* **A statement form** (option F) and whether it is worth a second syntax
  before a program asks for it.

## References

Spec and implementation sections referred to above:
[§1.2 memory model](../goose_spec.md#12-memory-model),
[§1.3 the stack invariant](../goose_spec.md#13-the-stack-invariant),
[§6.5 `for`](../goose_spec.md#65-for),
[§7.6 static function values](../goose_spec.md#76-static-function-values),
[§7.8 recursion](../goose_spec.md#78-recursion),
[§7.12 `simd fn`](../goose_spec.md#712-simd-fn-versions-per-instruction-set),
[§9.1 the outlives rule](../goose_spec.md#91-the-outlives-rule),
[§9.2 roots](../goose_spec.md#92-roots-and-the-depth-check),
[§9.5 writability](../goose_spec.md#95-writability),
[§10.3 stack assignment](../goose_spec.md#103-stack-assignment-deterministic-recipe),
[§10.4 runtime environment](../goose_spec.md#104-runtime-environment),
[§11.2 concurrency](../goose_spec.md#112-concurrency);
[implementation.md §6.3](../implementation.md#63-globals-and-program-instances),
[§6.4](../implementation.md#64-the-calling-convention-c3),
[§6.8](../implementation.md#68-threads-and-queues),
[§6.13](../implementation.md#613-functions-with-versions-simd-fn-and-simd-for),
[§7](../implementation.md#7-the-runtime);
[reference §22 threads](../reference.md#22-threads);
[llm_frontier.md §3.4](llm_frontier.md#34-effects-pure-and-frames),
[§4.1](llm_frontier.md#41-distinct-roots-as-restrict),
[§4.3](llm_frontier.md#43-par-for-shared-memory-iteration-proven-race-free),
[§4.4](llm_frontier.md#44-explicit-simd);
[coroutines.md §2.2](coroutines.md#22-the-recursion-rule-is-the-coroutine-rule);
[analysis_inventory.md §2](analysis_inventory.md#2-what-is-tracked-where),
[§5.6](analysis_inventory.md#6-loops-two-iteration-check-instead-of-name-scans-small-effort-independent).
The issue: [goose#234](https://github.com/aardappel/goose/issues/234).
The measurements: `bench/fork_cost/spawn_cost.goose`,
`bench/fork_cost/pool_cost.c`.

[ispc]: https://ispc.github.io/ispc.html "ISPC user's guide: tasking model, foreach, uniform and varying"
[ispc-mandel]: https://raw.githubusercontent.com/ispc/ispc/main/examples/cpu/mandelbrot_tasks/mandelbrot_tasks.ispc "ISPC: Mandelbrot with launch and foreach"
[ispc-tasksys]: https://raw.githubusercontent.com/ispc/ispc/main/examples/common/tasksys.cpp "ISPC: the example task systems"
[ispc-paper]: https://www.pharr.org/matt/assets/ispc.pdf "Pharr and Mark: ispc, a SPMD compiler for high-performance CPU programming (InPar 2012)"
[ispc-perf]: https://ispc.github.io/perf.html "ISPC performance: one core and four cores"
[mojo-matmul]: https://github.com/modular/modular/blob/83284b5b3cfc163bcccd44f1fbca15bcb52d7ec8/examples/mojo/matmul.mojo "Mojo: the matmul example, parallelize over rows with vectorize inside (last revision before its removal, May 2025)"
[mojo-vectorize]: https://mojolang.org/docs/std/algorithm/backend/vectorize/vectorize/ "Mojo: vectorize"
[mojo-runtime]: https://mojolang.org/docs/std/runtime/parallelism_level/ "Mojo: parallelism_level, the runtime's worker threads"
[halide]: https://halide-lang.org/ "Halide: the algorithm and the schedule"
[halide-blur]: https://raw.githubusercontent.com/halide/Halide/main/apps/blur/halide_blur_generator.cpp "Halide: the blur generator's CPU schedule"
[halide-pldi13]: https://people.csail.mit.edu/jrk/halide-pldi13.pdf "Ragan-Kelley et al.: Halide (PLDI 2013), parallel loops lowered to closures and a task queue"
[halide-pool]: https://raw.githubusercontent.com/halide/Halide/main/src/runtime/thread_pool_common.h "Halide runtime: the thread pool"
[omp-parallel]: https://www.openmp.org/spec-html/5.1/openmpse14.html "OpenMP 5.1 §2.6: the parallel construct; the encountering thread is thread 0"
[omp-for-simd]: https://www.openmp.org/spec-html/5.1/openmpsu49.html "OpenMP 5.1 §2.11.5: simd and for simd"
[omp-pfs]: https://www.openmp.org/spec-html/5.1/openmpsu77.html "OpenMP 5.1 §2.16.5: parallel for simd"
[omp-reduction]: https://www.openmp.org/spec-html/5.0/openmpsu107.html "OpenMP 5.0 §2.19.5: reduction clauses, order unspecified"
[omp-wait]: https://gcc.gnu.org/onlinedocs/libgomp/OMP_005fWAIT_005fPOLICY.html "libgomp: OMP_WAIT_POLICY"
[gomp-spin]: https://gcc.gnu.org/onlinedocs/libgomp/GOMP_005fSPINCOUNT.html "libgomp: GOMP_SPINCOUNT"
[libgomp-parallel]: https://gcc.gnu.org/onlinedocs/libgomp/Implementing-PARALLEL-construct.html "libgomp: how PARALLEL is implemented"
[libgomp-team]: https://raw.githubusercontent.com/gcc-mirror/gcc/master/libgomp/team.c "libgomp team.c: thread reuse and the master thread in the team"
[kmp-blocktime]: https://openmp.llvm.org/design/Runtimes.html "LLVM OpenMP runtime: KMP_BLOCKTIME, KMP_DETERMINISTIC_REDUCTION"
[epcc-rerun]: https://github.com/vchuravy/ThreadTeams.jl/issues/46 "EPCC syncbench rerun: parallel for overheads on a Ryzen 5950X and an Apple M1"
[cpp-policy]: https://en.cppreference.com/w/cpp/algorithm/execution_policy_tag_t "C++ execution policies: seq, par, unseq, par_unseq"
[cpp-draft]: https://eel.is/c++draft/algorithms.parallel "C++ standard: vectorization-unsafe functions"
[gcc9]: https://gcc.gnu.org/gcc-9/changes.html "GCC 9: parallel algorithms require TBB"
[msvc-exec]: https://learn.microsoft.com/en-us/cpp/standard-library/execution?view=msvc-170 "MSVC: parallel algorithms on the Windows thread pool"
[tbb-pfor]: https://oneapi-spec.uxlfoundation.org/specifications/oneapi/latest/elements/onetbb/source/algorithms/functions/parallel_for_func "oneTBB: parallel_for"
[tbb-part]: https://uxlfoundation.github.io/oneTBB/main/tbb_userguide/Partitioner_Summary.html "oneTBB: partitioners"
[tbb-grain]: https://www.intel.com/content/www/us/en/docs/onetbb/developer-guide-api-reference/2023-1/controlling-chunking.html "oneTBB: controlling chunking, the 100,000-cycle rule"
[tbb-arena]: https://oneapi-spec.uxlfoundation.org/specifications/oneapi/latest/elements/onetbb/source/task_scheduler/task_arena/task_arena_cls "oneTBB: task_arena"
[opencilk-spec]: https://cilk.mit.edu/docs/OpenCilkLanguageExtensionSpecification.htm "OpenCilk language extension specification: cilk_for, grainsize, reducers"
[opencilk-reducers]: https://www.opencilk.org/doc/reference/reducers/ "OpenCilk: reducers"
[cilk5]: https://www.fftw.org/~athena/abstracts/abstract17.html "Frigo, Leiserson, Randall: the implementation of the Cilk-5 multithreaded language (PLDI 1998)"
[gcc8]: https://gcc.gnu.org/gcc-8/changes.html "GCC 8: Cilk Plus removed"
[icc191]: https://www.intel.com/content/www/us/en/developer/articles/release-notes/c-compiler-legacy/19-1-macos-for-psxe2020.html "Intel C++ 19.1: Cilk Plus removed"
[rust-scope]: https://doc.rust-lang.org/std/thread/fn.scope.html "Rust: std::thread::scope"
[rust-sync]: https://doc.rust-lang.org/std/marker/trait.Sync.html "Rust: Sync"
[rust-chunks]: https://doc.rust-lang.org/std/primitive.slice.html#method.chunks_mut "Rust: chunks_mut"
[rust-24292]: https://github.com/rust-lang/rust/issues/24292 "Rust issue 24292: JoinGuard is unsound (the leakpocalypse)"
[rfc-1066]: https://rust-lang.github.io/rfcs/1066-safe-mem-forget.html "Rust RFC 1066: safe mem::forget"
[rfc-3151]: https://rust-lang.github.io/rfcs/3151-scoped-threads.html "Rust RFC 3151: scoped threads"
[rayon-join]: https://docs.rs/rayon/latest/rayon/fn.join.html "rayon: join"
[rayon-chunks]: https://docs.rs/rayon/latest/rayon/slice/trait.ParallelSliceMut.html#method.par_chunks_mut "rayon: par_chunks_mut"
[rayon-foreach]: https://docs.rs/rayon/latest/rayon/iter/trait.ParallelIterator.html#method.for_each "rayon: for_each takes Fn + Sync + Send"
[rayon-faq]: https://github.com/rayon-rs/rayon/blob/main/FAQ.md "rayon FAQ: two closures cannot mutate one slice"
[rayon-sum]: https://docs.rs/rayon/latest/rayon/iter/trait.ParallelIterator.html#method.sum "rayon: sum is not deterministic for floats"
[spice]: https://github.com/judofyr/spice "Spice: measured rayon::join overhead"
[se-0302]: https://github.com/apple/swift-evolution/blob/main/proposals/0302-concurrent-value-and-concurrent-closures.md "Swift SE-0302: Sendable"
[se-0304]: https://github.com/apple/swift-evolution/blob/main/proposals/0304-structured-concurrency.md "Swift SE-0304: structured concurrency; disjoint captured writes declined"
[swift-forum]: https://forums.swift.org/t/concurrent-work-on-array/79276 "Swift forums: concurrent work on an array under Swift 6"
[jep-453]: https://openjdk.org/jeps/453 "JEP 453: structured concurrency"
[kotlin-scope]: https://kotlinlang.org/docs/coroutines-basics.html "Kotlin: a parent waits for its children"
[njs]: https://vorpus.org/blog/notes-on-structured-concurrency-or-go-statement-considered-harmful/ "Smith: notes on structured concurrency (2018)"
[chapel-forall]: https://chapel-lang.org/docs/language/spec/data-parallelism.html "Chapel: forall and dataParTasksPerLocale"
[chapel-forall-guide]: https://chapel-lang.org/docs/users-guide/datapar/forall.html "Chapel users guide: forall is the programmer's assertion"
[chapel-foreach]: https://chapel-lang.org/docs/technotes/foreach.html "Chapel: the foreach loop"
[chapel-both]: https://chapel.discourse.group/t/vectorized-and-parallell-loops-can-i-have-both/13082 "Chapel discourse: forall's per-task loop is a foreach"
[futhark-perf]: https://futhark.readthedocs.io/en/latest/performance.html "Futhark: nested parallelism per backend"
[futhark-msc]: https://futhark-lang.org/student-projects/duc-msc-thesis.pdf "Tran: a multicore backend for Futhark (2020)"
[futhark-ispc]: https://www.futhark-lang.org/student-projects/ispc-bsc-thesis.pdf "Malling et al.: an ISPC backend for Futhark (2022)"
[futhark-0-21-13]: https://futhark-lang.org/blog/2022-07-07-futhark-0.21.13-released.html "Futhark 0.21.13: ISPC backend numbers"
[julia-threads]: https://docs.julialang.org/en/v1/base/multi-threading/ "Julia: Threads.@threads, :static and :dynamic"
[julia-simd]: https://docs.julialang.org/en/v1/manual/performance-tips/ "Julia: @simd"
[julia-reduce]: https://docs.julialang.org/en/v1/base/collections/#Base.reduce-Tuple{Any,%20Any} "Julia: reduce's associativity is implementation dependent"
[pony-caps]: https://tutorial.ponylang.io/reference-capabilities/reference-capabilities.html "Pony: reference capabilities"
[verona]: https://arxiv.org/abs/2309.02983 "Arvidsson et al.: Reference capabilities for flexible memory management (Verona, OOPSLA 2023)"
[dpj]: https://dl.acm.org/doi/10.1145/1640089.1640097 "Bocchino et al.: a type and effect system for Deterministic Parallel Java (OOPSLA 2009)"
[dpj-tutorial]: https://dpj.cs.illinois.edu/DPJ/Download_files/DPJTutorial.html "DPJ tutorial: disjoint array updates"
[parasail-qs]: https://parasail-programming-language.blogspot.com/2010/12/parallel-quicksort-in-parasail-and.html "Taft: parallel quicksort in ParaSail, slices proven disjoint"
[parasail-embedded]: https://www.embedded.com/?p=4375616 "Taft: ParaSail, less is more with multicore"
[gcd]: https://en.wikipedia.org/wiki/GCD_test "The GCD dependence test"
[banerjee]: https://en.wikipedia.org/wiki/Banerjee_test "The Banerjee dependence test"
[omega]: https://dl.acm.org/doi/10.1145/125826.125848 "Pugh: the Omega test (Supercomputing 1991)"
[gcc-ivdep]: https://gcc.gnu.org/onlinedocs/gcc/Loop-Specific-Pragmas.html "GCC: #pragma GCC ivdep"
[gcc-vec]: https://gcc.gnu.org/onlinedocs/gcc/Vector-Extensions.html "GCC: vector extensions"
[llvm-parallel]: https://llvm.org/docs/LangRef.html#llvm-loop-parallel-accesses "LLVM: llvm.loop.parallel_accesses"
[chase-lev]: https://www.dre.vanderbilt.edu/~schmidt/PDF/work-stealing-dequeue.pdf "Chase and Lev: dynamic circular work-stealing deque (SPAA 2005)"
[futex]: https://man7.org/linux/man-pages/man2/futex.2.html "futex(2)"
[waitonaddress]: https://learn.microsoft.com/en-us/windows/win32/api/synchapi/nf-synchapi-waitonaddress "Windows: WaitOnAddress"
