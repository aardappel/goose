# Parallel loops: what is still open

A loop marked `simd for`, `par for` or `par simd for` runs its iterations on
SIMD lanes, on the threads of a pool, or on both, and computes what the plain
`for` computes. This document is about what such loops cannot do yet: writes
that the ownership rule has no form for, kernels that the lanes compute
slower than they could, and uneven work on the thread pool. What exists is
specified in
[spec §11.3](../goose_spec.md#113-parallel-loops-simd-for-par-for-par-simd-for),
explained for users in [parallel_loops.md](../parallel_loops.md), and
described for people working on the compiler in
[implementation.md §6.16](../implementation.md#616-par-for-and-simd-for).

<details>
<summary>Table of contents</summary>

- [1. What Goose has today](#1-what-goose-has-today)
  - [1.1 Constraints on later work](#11-constraints-on-later-work)
- [2. Ownership beyond the structural rule](#2-ownership-beyond-the-structural-rule)
  - [2.1 Disjointness by proof](#21-disjointness-by-proof)
  - [2.2 Gaps in the structural rule](#22-gaps-in-the-structural-rule)
  - [2.3 The index of a minimum](#23-the-index-of-a-minimum)
  - [2.4 Testing a change to the rule](#24-testing-a-change-to-the-rule)
- [3. The lanes](#3-the-lanes)
  - [3.1 Constructs that are not lowered](#31-constructs-that-are-not-lowered)
  - [3.2 Math functions](#32-math-functions)
  - [3.3 Integers that stay 64 bits wide](#33-integers-that-stay-64-bits-wide)
  - [3.4 Loops that lose in lanes](#34-loops-that-lose-in-lanes)
  - [3.5 Smaller costs of the generated code](#35-smaller-costs-of-the-generated-code)
  - [3.6 Loops left to the C compiler](#36-loops-left-to-the-c-compiler)
  - [3.7 Instruction sets and C compilers](#37-instruction-sets-and-c-compilers)
  - [3.8 Vector types and the GPU](#38-vector-types-and-the-gpu)
- [4. The thread pool](#4-the-thread-pool)
  - [4.1 Uneven iterations](#41-uneven-iterations)
  - [4.2 Several programs forking at once](#42-several-programs-forking-at-once)
  - [4.3 Smaller points](#43-smaller-points)
- [5. Bodies without a data stack](#5-bodies-without-a-data-stack)
- [6. Smaller language questions](#6-smaller-language-questions)
- [7. What waits for what](#7-what-waits-for-what)
- [8. Considered and not chosen](#8-considered-and-not-chosen)
- [References](#references)

</details>

## 1. What Goose has today

* **Ownership.** Everything a marked loop captures is read-only in its body.
  An iteration writes what it owns: the element a `for &x` binds, the element
  `a[i]` at the loop's index, the run `a.chunk(i, n)` or
  `a.chunk_at(bounds, i)`, and its own locals. The compiler checks this, and
  checks that no other iteration reads what one writes. Two parameters are
  told apart by their types or by `distinct`. The programmer never asserts
  independence.
* **Reductions.** An integer variable accumulated under one operator, or by
  `x = min(x, e)` or `x = max(x, e)`, ends as in the sequential loop. A float
  is accumulated only if it is declared `reduce var`, in a fixed order of at
  most 256 blocks and 16 lanes, so its bits do not depend on the threads, the
  lanes or the machine.
* **Threads.** A `par for` is cut into one contiguous chunk per thread. The
  chunks run on a pool that starts at the first fork, sized a little below
  the number of logical CPUs, while the calling thread runs a chunk of its
  own and then waits. A warm fork costs a few microseconds. Under `goose run`
  the loop runs in place.
* **Lanes.** For a `simd for` the compiler makes the lanes itself
  (`src/codegen_spmd.h`). Values that differ between iterations become
  vectors and branches on them become masks, as in ISPC ([ispc-paper]), but
  which values those are is inferred. Integers that are proven to fit 32
  bits, or tested to at the loop's entry, are computed in 32-bit lanes. A
  function that holds a `simd for` is built once per instruction set, and
  `--simd` narrows that. On the ten kernels of `bench/spmd` that have an ISPC
  version, clang's code at AVX2 runs at ISPC's speed or better on seven
  (`bench/spmd/RESULTS.md`).
* **Unmarked loops.** The bounds-check pass finds innermost loops whose
  iterations are independent and tells MSVC and gcc so
  ([implementation.md §5.13](../implementation.md#513-loops-with-independent-iterations)).

### 1.1 Constraints on later work

These decisions bound every extension below:

* **The schedule is not observable.** A marked loop has no meaning of its own
  beside the plain loop's. This excludes thread ids, lane counts, chunk
  sizes, barriers, atomics and operations between lanes. It also lets a
  backend ignore the qualifiers.
* **Independence is decided in the type checker**, per specialization and
  before any optimization, so the answer is the same at every `-O` level.
* **The parent is dormant.** No code of the enclosing function runs while the
  children do, and a data stack never moves what lies on it. Every reference
  and slice a body captures therefore stays valid without copying, counting
  or locking.
* **A body needs no data stack.** Its locals have fixed sizes, so it runs on
  any thread's native stack ([section 5](#5-bodies-without-a-data-stack)).
* **A `simd for` body is one piece of code.** Every Goose call in it is
  inlined, so no calling convention hands a vector or a mask to a function.
  Code built for one instruction set must not pass a wide vector to code
  built for another.
* **The scalar loop stays.** It runs the iterations that do not fill a
  vector, and the whole loop in a debug build and under TinyCC. A construct
  in lanes must therefore leave the scalar loop's bits, a NaN's sign and
  payload excepted.
* **Threads are for long loops.** A `par for` with less than about a
  millisecond of sequential work comes out slower than the plain loop. A
  proposal that only makes small forks cheaper is worth little.

## 2. Ownership beyond the structural rule

### 2.1 Disjointness by proof

Today's rule is structural. The element at the loop's index and the chunk at
it are disjoint by construction, and the compiler proves nothing. Rust
reached the same place through its library: `chunks_mut` ([rust-chunks]) and
rayon's `par_chunks_mut` ([rayon-chunks]) are how parallel Rust writes to one
array. The kernels of `bench/spmd` and the parallel blur of `bench/goose` are
written this way.

The rule refuses these loops, although no two iterations of them touch one
element:

```goose
// A stride: four outputs per input.
par for i in xs.len { for b in 4 { out[i * 4 + b] = xs[i]; } }

// A row taken as a slice.
par for y in 0..H { let d = dst[y * W..(y + 1) * W]; ... }

// The even elements from the odd ones.
par for i in 1..a.len / 2 { a[2 * i] = (a[2 * i - 1] + a[2 * i + 1]) * 0.5; }
```

The first two have a structural spelling: `out.chunk(i, xs.len)` is the four
outputs where `out.len == xs.len * 4`, and `dst.chunk(y, H)` is the row. A
write in reverse order can become a read in reverse order. The third has
none, because an array the iterations write may be read only at the loop's
index. It has to be split into two arrays. So a proof would admit a few
kernels that cannot be written today, and spare the others a rewrite.

**The judgement.** For two different iterations, every place one writes must
be disjoint from every place the other reads or writes. The compiler already
asks this of unmarked loops (`src/loopdep.h`). It writes an index as `k * i`
plus terms the loop leaves alone plus a constant, and compares two accesses.
What it finds today, as `goose check --claims` reports it:

| Loop | Independent? |
|---|---|
| `for i in w { a[j * w + i] = ...; }` | yes |
| `for i in xs.len { a[i * 4] = ...; }` | yes |
| `for i in n { a[i * 4] = ...; }`, with `n` a parameter | not shown |
| `for i in n { a[i * w] = ...; }` | not shown |
| `for y in h { for x in W { a[y * W + x] = ...; } }`, the outer loop | not judged: it holds a loop |

The third row is a real case. Integers wrap in a release build, so `i * 4` is
one value for two counters that lie 2^62 apart. The proof needs a bound on
the counter, which a length or a literal gives and a parameter does not.

**What a language rule would need beyond that:**

1. *A place in the checker.* `loopdep.h` runs after the optimizer, on code
   that is already inlined, and uses the facts of the bounds-check pass.
   Ownership is decided earlier. The index arithmetic carries over. The
   facts, such as the bounds of an inner loop's variable, do not exist in the
   checker and would have to be found there.
2. *Nested loops.* In `dst[y * W + x]` two rows are apart only because
   `0 <= x < W`. That is linear for a constant `W`. For a variable `w` it is
   a product of two unknowns that may wrap, so a bound on `w` is needed too.
3. *Slices.* A slice taken in the body, such as `dst[y * W..(y + 1) * W]`,
   has to become something the iteration owns.
4. *A fixed core.* The specification has to list the index shapes every
   implementation accepts, as
   [§7.14](../goose_spec.md#714-checkfree-fn-no-bounds-check-left) does for
   `checkfree`. Otherwise it depends on the compiler's version whether a
   program compiles.
5. *Messages that name the missing fact*, so that the program can supply it
   with an `assert` or a `requires` clause.
6. *Something for the lanes.* The lane lowering stores at the loop's index or
   at the stride of a struct element's field. A `simd for` with any other
   stride would be accepted and then left to the C compiler.

**Cost.** The judgement and its messages were estimated at about 1,000 lines
before `loopdep.h` existed. That file has 640 lines and answers a simpler
question.

**A report first.** Before any of this, the judgement should run over the
loops of `bench/` and `samples/` and list those it would admit and the
structural rule refuses. If they are few, the rule is not worth its size.

**Prior art.** Deterministic Parallel Java proves such writes from region
annotations ([dpj]). ParaSail proves at a call that two slices do not overlap
([parasail-qs]). For the general affine case the compiler literature has the
GCD test, the Banerjee test and the Omega test ([omega]). Swift shows what
happens with neither chunks nor proof: writes to disjoint elements of one
array from child tasks are an error, and the answer given is an unsafe
pointer ([swift-forum]).

### 2.2 Gaps in the structural rule

Each of these is refused although the iteration owns what it writes, or reads
nothing that another one writes. They are independent of each other and of
[2.1](#21-disjointness-by-proof).

* **A chunk of a struct's field.** `w.pos[k]` is owned where `pos` is an
  array inside `w`, and `w.pos.chunk(k, n)` is not. The remedy is
  `let pos = w.pos[..];` before the loop. Root structs of parallel columns
  ([soa.md](soa.md) (struct-of-arrays layout)) make this common.
* **A nested function that writes the iteration's element.** With
  `fn set() { a[i] = i; }` declared in the body, the call `set()` counts as a
  write of the captured `a`. Passing `a[i]` as an argument works.
* **A slice stored in an element.** For `struct Job { input: const i64[:],
  out: i64 }` and a parameter `jobs: Job[:]`, an iteration cannot read
  through `jobs[i].input` and write `jobs[i].out`, because the slice might
  point into `jobs`. Writing the results to an array of their own works.
* **A partition count declared in the body.** `let n = 4; a.chunk(i, n)` is
  refused because `n` belongs to the iteration, although its value is the
  same in all of them. Declaring it before the loop works.
* **Two messages.** A write through a slice taken in the body, and one
  through a chunk of a struct's field, are refused with the general text
  "cannot assign through this path". The other refusals name the rule and
  the forms that are owned.

### 2.3 The index of a minimum

`best = min(best, x)` is a reduction, but the position of the minimum is not.
This loop is refused:

```goose
par for x, i in xs { if x < best { best = x; at = i; } }
```

A program finds the position per chunk, and compares the chunks afterwards:

```goose
par for k in P {
    let c = xs.chunk(k, P);
    for i in c.len { if at[k] < 0 || c[i] < c[at[k]] { at[k] = i; } }
}
```

The recognized form would be the `if` above: one comparison of an expression
with the accumulated value, and assignments of that expression and of the
loop's index. Kokkos has the pair as `MinLoc`, and as `MinFirstLoc` where the
first index is wanted on a tie, which makes the result deterministic. Goose
needs the second, since the strict `<` of the sequential loop keeps the first
index. The chunks of the threads are folded in order, so there `<` is enough.
The lanes of a vector hold interleaved iterations, so folding them has to
compare the indices of equal values as well. A `NaN` element has to be
skipped, and a `NaN` initial value kept, as `min` does.

It is open whether this is worth a checker rule, or whether a function in
`std` over chunks serves as well.

### 2.4 Testing a change to the rule

The rule is what stands between a program and a data race, and a mistake in
it is silent. Reviews that set out to break it found many programs that it
accepted and should have refused. They are fixed and have fixtures
(`test/errors_tc/par_for_*.goose`). Many lay one level away from a case the
rule handled: a slice inside a struct inside an element, a result returned
from a call, a variable captured by a nested function, a reference loaded
from a global.

So a change to the rule needs, beside its own fixtures, a search over those
neighbours: each shape it admits, reached through a holder, a call, a nested
function, a block, a global and a second marked loop. The differential fuzzer
(`test/spmd_fuzz.py`,
[testing.md](../testing.md#differential-fuzzing-of-simd-for)) does not cover
this. It generates programs that pass the checker by construction, and
compares what their code computes. The suite has no generator of programs
that race on purpose.

## 3. The lanes

A loop that is not lowered keeps the scalar loop, so everything in this
section is about speed. `--simd-report` names the construct and line that
kept a loop from being lowered, each statement that runs lane by lane, and
each value that stays 64 bits wide.

### 3.1 Constructs that are not lowered

| Construct | What happens today |
|---|---|
| a `match` on a varying value with a `break`, `continue` or `return` in an arm | the loop is not lowered |
| a jump that skips part of an expression, `out[i] = if c { continue; } else { v };` | the loop is not lowered |
| a slice or chunk that differs between iterations, `a.chunk(i, n)` | the loop is not lowered |
| a `defer` in the body | the loop is not lowered |
| a range with an index binder, or a binder of a type other than its range's | the loop is not lowered |
| a sequence whose elements are references, or whose index binder has a type of its own, such as an index type | the loop is not lowered |
| any other `match` on a varying value | runs lane by lane |
| a call with several results | runs lane by lane |
| an array of the body at an index that differs between iterations | runs lane by lane |

None of these is excluded by the design. They are constructs the emitter has
not been taught. The fuzzer meets the `match` with a jump most, in 7 to 9% of
its loops, though no kernel has one.

A slice that differs per lane is a pointer and a length per lane, and each
element read through it a gather. Where the run is long, the loop over the
run is the one to mark, inside a plain `for` or a `par for`, and that works
today.

A call with several results costs little where it is rare. The one such call
of the ambient-occlusion kernel takes 3 to 6% of its time.

### 3.2 Math functions

`sqrt`, `abs`, `floor`, `ceil` and `trunc` are lane operations. `sin`, `cos`,
`exp`, `log` and `pow` are calls into the C library, once per lane that is
on. That leaves the scalar loop's bits, and is slow.

The remedy is to write them in Goose. A Goose function is inlined and lowered
like the rest of the body, and leaves the same bits in the scalar loop. ISPC's
own math library is built this way. The option-pricing kernel of `bench/spmd`
carries its own `exp` and `log`. It runs 3.0 times as fast as its scalar loop
at AVX2 under clang, which is ISPC's speed. The guide shows such a function
([parallel_loops.md §7.7](../parallel_loops.md#77-a-math-function-written-in-goose)).

To decide:

* whether they replace `math`'s externs or stand beside them. Replacing them
  gives one result on every platform, which the C libraries do not, and
  changes the last digits of programs that run today;
* what accuracy they promise, which decides how long they are.

They would be measured as the options kernel is, against ISPC's versions, and
their accuracy against the C library's results.

### 3.3 Integers that stay 64 bits wide

Goose's integer has 64 bits, and a loop over `f32`s holds eight lanes in a
256-bit register. An `i64` that differs between lanes then takes two
registers. Where the bounds-check pass bounds its value, the lanes compute it
in 32 bits. These cases are left:

* **A float cast that is clamped at once.** In
  `clamp(floor(x) as i64, 0, 255)` the cast has no bound, so it stays wide
  although its only use is small. The volume kernel shows the price of wide
  casts: its three coordinates are such values, it runs at 76% of ISPC's
  speed at AVX2, and with `as i32` written on them the lowered loop took two
  thirds of its time. A 32-bit conversion that saturates would do for a
  clamp, wherever the value lies in the range of `i64`. Past that the scalar
  cast wraps, and those lanes need the slow path. A cast that is masked at
  once, as in `(x as i64) & 255`, needs no new conversion, since the 32-bit
  cast wraps to the same low bits.
* **A length as a bound.** For `while k < n` with `n` a parameter, the loop
  tests at its entry that `n` lies within 2^30, and runs a version with
  32-bit lanes if it does. For `while k < ys.len` it does not, and `k` stays
  wide. The length of a captured slice does not change either, and could be
  one of the assumptions the entry test makes.
* **`i64` elements** read from memory, and `u32` values that use their top
  bit. Neither fits an `i32`.

### 3.4 Loops that lose in lanes

A `simd for` that accumulates is lowered only where measurement says that the
lanes win: `Spmd::When` decides by the body, the C compiler and the register
width (`bench/spmd/REDUCTIONS.md`). Every other lowered
loop runs in lanes at every width. The main cases known to lose against the
scalar loop of the same build, the first four of them kernels of
`bench/spmd`:

| Loop | Where | Speed of the lanes |
|---|---|---|
| particles, an array of structs updated in place | MSVC, SSE2 to AVX-512 | 0.66 to 0.87 |
| volume | MSVC and gcc, SSE2 | 0.61, 0.64 |
| branchy | clang and gcc, SSE2 | 0.59, 0.84 |
| rayhit | clang, SSE2 | 0.88 |
| a reduction that counts set bits by clearing the lowest | every compiler, from AVX2 up | 0.2 to 0.4 |
| `t += (x as i64) * ys[i]` with `i32` elements | MSVC, AVX2 | 0.5 |

Three kinds of work follow from the table:

* **An operation that loads a whole struct element.** The lanes load each
  field of an element at the element's stride, one by one. Loading the
  elements whole and transposing registers is the thing to try for particles
  under MSVC. For data that is hot by field, the layout is the better answer
  ([soa.md](soa.md)).
* **A rule for SSE2.** With four lanes and neither a blend nor a gather,
  branches and lookups are expensive. Most programs do not meet this, because
  a function with a `simd for` runs its AVX2 or AVX-512 version where the CPU
  has one. A program built with `--simd sse2` does. It is open whether
  `Spmd::When` should cover loops without a reduction.
* **Two patterns.** C compilers recognize the bit-counting loop and count the
  bits at once, and MSVC has an instruction for the widening product that the
  lane layer does not use.

**The number of lanes.** The narrowest varying number of a body sets it, with
no value taking more than four registers. A loop over bytes with `f32`
temporaries therefore spends four registers on every float. Whether the rule
needs an estimate of cost beyond that cap waits for a kernel that shows it.

### 3.5 Smaller costs of the generated code

* **A masked last vector.** The iterations that do not fill a vector run the
  scalar loop, which doubles the code of the body. ISPC runs one more vector
  under a mask of the lanes that exist. This needs every operation to be safe
  under a mask at the top level of the body. The scalar loop would still be
  needed for builds without lanes.
* **Masks at AVX-512.** Over the vector extensions, which clang uses, a mask
  is a vector. Over the intrinsics, which MSVC and gcc use on x86-64, it is a
  mask register. Neither is better throughout. Built with clang at AVX-512,
  the Mandelbrot takes 12.7 ms with the first and 18.6 with the second, but
  rayhit 12.2 against 10.3. MSVC's Mandelbrot is slow as well (17.4), and
  gcc's over the same intrinsics is not (11.9, under WSL), so mask registers
  alone are not the cause. It has not been found.
* **Constants under MSVC.** MSVC folds a vector addition of zero wrongly, so
  the layer hides from it every splat that might be zero (`msvc-add-zero` in
  `test/cc_bugs/README.md`). A `const` field that is
  known not to be zero is hidden as well, because it reaches the layer by
  name. The volume kernel at AVX-512 takes 47 ms for that reason where it
  took 37. Passing the value of a `const` as a literal would avoid it.
* **MSVC on volume and noise.** At AVX2 these take 2.4 and 1.6 times clang's
  time. Clang over the same intrinsics loses much less, so most of it is
  MSVC's code for them. It has not been taken apart.

### 3.6 Loops left to the C compiler

A `simd for` that is not lowered is a scalar loop under each C compiler's
statement that its iterations are independent. Under clang that is
`vectorize(assume_safety)`, which also overrides clang's cost model, so it
may vectorize a loop that is faster without. It also brings the loop near a
miscompile of clang's (`clang-uniform-division` in
`test/cc_bugs/README.md`), which Goose avoids by keeping
a loop that divides scalar. Without the statement clang vectorizes what it
can prove, and tests at run time whether arrays overlap.

The alternative is to state facts and leave the decision to clang: `restrict`
on arrays the checker knows to be apart, which
[llm_frontier.md](llm_frontier.md) discusses. Not decided. The other way to
state it, `__builtin_assume_separate_storage`, gains nothing: clang refused no
independent loop for want of it.

The related question is the chunk loop of a `par for`. Its iterations are
independent by the same check, but the C compiler is not told, since the
program wrote `par` and not `par simd`, and the inference for unmarked loops
skips marked ones. It has been left out so that how a loop is compiled can be
read from its keywords. The first `par for` whose chunk loop is slower for
this reason would decide it.

### 3.7 Instruction sets and C compilers

* **arm64.** Under clang and gcc the lanes are built from vector extensions,
  so they exist there, 128 bits wide. `bench/spmd` has no numbers for it, and
  its scripts run on Windows and WSL only.
* **MSVC on arm64** has no lanes. The intrinsics layer is written for x86.
* **The size of the intrinsics layer.** It is a generated header of 2.5 MB
  (`scripts/gen_spmd_intrin.py`), of which a program with lowered loops gets
  the sections for its lane widths, about 0.6 MB for 32-bit lanes. That adds
  around 100 ms to a default MSVC build. The compiler could write only the
  operations a program uses, which would move the generator into the
  compiler.
* **Mixed encodings under MSVC.** MSVC accepts AVX2 intrinsics in a function
  of a file built for SSE2, which is how the versions work there. The scalar
  float code of such a function is encoded without VEX. Mixing the two has a
  cost on Intel CPUs, which has not been measured.
* **`--simd` in the program.** The instruction sets are a build option. A
  program that knows its target could declare it instead.
* **More levels.** The levels are SSE2, AVX2 with FMA, and AVX-512 with its
  VL, BW and DQ parts. Whether one between them is worth a name is open.
  Each level is another copy of every function with a `simd for`.

### 3.8 Vector types and the GPU

**Vector types.** A type such as `f32x8` with masks and shuffles, as Zig's
`@Vector` and Rust's `std::simd` have, serves a different need from a marked
loop. A shuffle or a byte trick, as in base64 or hashing, has no form as a
loop body. The lane layer would be the implementation of such types. For
ordinary loops they are the worse tool: the width, the masks, the last
partial vector and a scalar twin are the programmer's, and nothing checks
that the twin computes the same. Fixed arrays are already vectors for
elementwise arithmetic ([spec §6.1](../goose_spec.md#61-operators)). Explicit
SIMD was requested in
[goose#487](https://github.com/aardappel/goose/issues/487), and the answer
was to see first how far `simd for` goes. [llm_frontier.md](llm_frontier.md)
(explicit SIMD) weighs the forms it could take.

**The GPU.** The body of a `simd for` is close to a compute shader: fixed-size
locals, one owned element per iteration, and no calls that stay calls. What
does not match and what a trip to the GPU costs beside these loops are in
[gpu.md](gpu.md). Its direction is a function declared `gpu fn` and compiled
as a shader, which the program dispatches, and no third qualifier on a loop:
a `gpu for` would hide the transfer that decides whether it helps, and could
not keep the plain loop's floats. Such a function is checked as the body of
a marked loop, and reaches its printer through this lowering's passes. On
the CPU it gets its lanes from a `simd for` around its call.

## 4. The thread pool

### 4.1 Uneven iterations

Each thread gets one contiguous chunk. Where the cost of an iteration varies
along the range, the join waits for the slowest chunk. The rows of a
Mandelbrot are the usual case, since those through the middle of the set cost
most. The table is for a 1024x1024 image with at most 256 iterations per
pixel, on 16 cores with 32 logical CPUs, in ms. In the shuffled order,
iteration `k` computes row `(k * 37) % 1024`. Each run is the best of 15, and
there were two or three runs, with other work on the machine (December 2026):

| | 8 threads | 29 threads, the default |
|---|---|---|
| `par for` over the rows in order | 30 to 31 | 10 to 13 |
| `par for` over the rows in a shuffled order | 16 to 17 | 9 to 11 |

The plain `for` takes 105 to 137 ms. At 8 threads the contiguous chunks lose
almost half the speed. More threads hide it, since the expensive rows are
then spread over more chunks.

A program can shuffle its rows only if the output may be shuffled too, since
an iteration owns the row at its own index. Where the costs are known ahead,
`chunk_at` cuts the work by cost instead of by count
([parallel_loops.md §7.11](../parallel_loops.md#711-uneven-partitions)). For
a Mandelbrot they are not known.

**A second mode of the pool.** Threads claim blocks of the range from an
atomic counter until none is left. Which thread runs a block then varies from
run to run, and no result can depend on it: an iteration writes only what it
owns, an integer reduction is exact in any order, and a float reduction is
defined by blocks of the range. The accumulators can stay per thread, because
a chunk starts from the value already in its accumulator. So the generated
code would stay as it is, and the change is to `gs_par_for` and to what a pool
thread does with a job.

To decide are the size of a block, and what picks the mode. It must not become
syntax, since the schedule is not part of the language. An environment
variable is the least. A default of a few blocks per thread would need no
choice. It would cost an atomic operation per block, and the threads would no
longer touch the same memory in every pass. The parallel blur, which makes
many passes over one image, is where that second cost would show.

Work stealing ([chase-lev]), as in TBB, Cilk and rayon, also balances nested
parallelism. It costs a queue per thread and gains nothing on even loops.
Halide does without it ([halide-pool]), and Futhark steals only for nested or
irregular parallelism ([futhark-msc]). Goose has no nested forks, so a
counter is enough.

### 4.2 Several programs forking at once

The pool belongs to the process and serves one fork at a time. A `thread_fn`
worker that reaches a `par for` while another thread's fork is running
executes its loop in place, on its own thread. That is correct and never
waits, but in a server whose workers all fork it is chance which of them get
threads.

The alternatives are to share the pool's threads among the forks that are
running, or to give each program instance a pool of its own, which multiplies
threads. OpenMP turns nested parallelism off by default. Goose's workers are
not nested but siblings, which is the harder case. A measurement on a server
with one worker per core, some of which also fork, is the way to decide.

A contained worker always runs its loops in place, because an abort on a pool
thread ends the process and an abort in a contained worker must not. To give
it threads, the pool thread would record the abort and finish, and the worker
would raise it as its own after the join.

### 4.3 Smaller points

* **Native stacks.** `thread_spawn` asks for at least 8 MB of native stack.
  On Linux and macOS a pool thread takes the system's default, which on macOS
  is 512 KB. A body may call a recursive function, so what fits on the
  calling thread may overflow on a pool thread. Asking for `thread_spawn`'s
  size there too is a few lines in `src/runtime/runtime_threads.h`.
* **Cache lines.** Two chunks of a byte array can meet inside one cache line,
  which costs a few transfers at the boundary. ISPC's examples pad their
  spans for this ([ispc-mandel]). The pool could round its own cuts to 64
  bytes for arrays of small elements. The lengths of `a.chunk(i, n)` are
  specified, so a program that wants it there uses `chunk_at`.
* **`goose run`.** Under TinyCC a `par for` runs in place. The pool itself
  belongs to the runtime, which a full C compiler built, but the program's
  own code cannot have thread-local storage there
  ([jit_backend.md](jit_backend.md) (threads)). Speed is not what that
  backend is for.

## 5. Bodies without a data stack

A body and everything it calls keep fixed-size locals, and no fixed local
above 4096 bytes. A growable scratch array, a string built by `str` or a
structure rendered by `format` is refused, because it would need a data stack
on a thread that has none. This is meant to stay so. A pool thread then holds
nothing but its native stack, and a fork stays cheap.

A program has these ways around it:

* size the output from the input, write into a chunk of it, and report a
  count per chunk, as a filter does;
* take scratch space from an array allocated before the loop,
  `scratch.chunk(k, P)`;
* format numbers into a limited array such as `u8[..32]`;
* use `thread_fn` workers, which have stacks, for work that builds
  structures.

If strings are wanted in a body, the extension is a buffer of a fixed size
that `format` can render a structure into, not a stack.

## 6. Smaller language questions

* **`print` in a body.** It is refused, because the order of the lines would
  depend on the schedule. Lines never interleave, so only their order would.
  Allowing it with an unspecified order would help debugging, and would end
  the claim that a marked loop computes what the plain loop does. The
  alternatives are to drop the qualifier while debugging, or to write into an
  element per iteration and print after the loop.
* **A statement form.** `par { f(a); g(b); }` would run unlike pieces of work
  at once, as ISPC's `launch` and `sync` and Cilk's `spawn` and `sync` do.
  The syntax does not exist. The rules on captured places and effects would
  carry over, but ownership would not: iterations are told apart by an index,
  and two statements would have to be told apart by what they write, as
  ParaSail does for the arguments of parallel calls ([parasail-qs]). No
  program has asked for it.

## 7. What waits for what

* The gaps of [2.2](#22-gaps-in-the-structural-rule), the native stacks of
  pool threads ([4.3](#43-smaller-points)) and each row of
  [3.1](#31-constructs-that-are-not-lowered) stand alone.
* The second mode of the pool ([4.1](#41-uneven-iterations)) stands alone.
* Ownership by proof ([2.1](#21-disjointness-by-proof)) starts with the
  report over existing loops, which decides whether it goes on. The
  `requires` clauses its messages would point to exist.
* Vector types ([3.8](#38-vector-types-and-the-gpu)) wait for library kernels
  that a loop cannot express.
* The sharing of the pool ([4.2](#42-several-programs-forking-at-once)) waits
  for a program that needs it.

## 8. Considered and not chosen

The request behind these loops
([goose#234](https://github.com/aardappel/goose/issues/234)) was for workers
that share memory with a waiting parent. In its measurements a transform of
128 MB took 151 ms on one core, 418 ms on eight workers through queues, which
copy the data in and out, and 50 ms in a prototype with eight pooled workers
in place.

* **Views handed to pooled `thread_fn` workers**, joined by `thread_wait` in
  the same scope. Thread ids are run-time values, so the checker cannot see
  the join. Rust's scoped threads rely on a closure instead of a guard, which
  a program could leak and so skip the join ([rfc-3151]).
* **Queue messages that borrow.** A view in a queue would need a run-time
  count of outstanding readers, and the language has no such lifetimes.
* **Work-stealing tasks** as the basis ([4.1](#41-uneven-iterations)).
* **Assertion by the programmer**, as OpenMP's `parallel for` and Chapel's
  `forall` have it. A wrong assertion is undefined behaviour.
* **Child programs**: bodies with data stacks of their own, which every pool
  thread would keep and rewind after each iteration. No program here needs
  them, and reserving, committing and releasing a stack costs a worker 7 to
  10 µs for each 2 GB region (`bench/fork_cost/spawn_cost.goose`, Windows).
  A form that appends each iteration's result to a growable array of the
  parent goes with them. It would cost a copy per result after the join,
  where chunks with a count each cost none.
* **Capability types** such as Rust's `Send` and `Sync`. They cannot say that
  iteration `i` writes element `i`.
* **Levels chosen by the compiler**, as Chapel's `forall` and Futhark's `map`
  do. The programmer writes `par`, `simd` or both, on the loop where the
  parallelism is.
* **Telling parameters apart by inference**, from what every caller passes.
  A failure showed at the loop, far from the call that caused it. `distinct`
  is checked at each call.
* **Reduction clauses**, as in OpenMP and Fortran. An accumulation is
  recognized by its shape, and `reduce var` marks the variable whose order
  changes.
* **Leaving `simd for` to the C compiler's vectorizer.** The pragma did
  almost nothing for bodies with control flow, under MSVC and clang
  (`bench/spmd/BASELINE.md`).
* **Vector types in place of the lanes.** They were the fallback if ordinary
  kernels could not be lowered, or came out far behind ISPC's. Neither
  happened.
* **ISPC's `uniform` and `varying`, and its operations between lanes.** The
  first are inferred. The second have no meaning in a plain loop.
* **A limit of 32 bits on indexing in lanes**, which ISPC has unless told
  otherwise. Narrowing by proof makes it unnecessary.
* **Writes at computed indices** (scatters). Two lanes could write one
  element. Partitioning covers the common cases.
* **A body that cannot abort** as a condition for either level. A check that
  stays costs one comparison per vector. Which abort is reported when several
  iterations would abort is unspecified instead.

## References

The issue is [goose#234](https://github.com/aardappel/goose/issues/234). The
measurements are in `bench/spmd/README.md` and
`bench/fork_cost`. The links above lead to:

* [ispc-paper], [ispc-mandel]: ISPC, its execution model and its Mandelbrot
  with tasks.
* [halide-pool], [futhark-msc], [chase-lev]: thread pools with and without
  work stealing.
* [rust-chunks], [rayon-chunks], [rfc-3151], [swift-forum]: disjoint writes
  and scoped threads in Rust and Swift.
* [dpj], [parasail-qs], [omega]: disjointness by proof.

[ispc-paper]: https://www.pharr.org/matt/assets/ispc.pdf "Pharr and Mark: ispc, a SPMD compiler for high-performance CPU programming (InPar 2012)"
[ispc-mandel]: https://raw.githubusercontent.com/ispc/ispc/main/examples/cpu/mandelbrot_tasks/mandelbrot_tasks.ispc "ISPC: Mandelbrot with launch and foreach"
[halide-pool]: https://raw.githubusercontent.com/halide/Halide/main/src/runtime/thread_pool_common.h "Halide runtime: the thread pool"
[futhark-msc]: https://futhark-lang.org/student-projects/duc-msc-thesis.pdf "Tran: a multicore backend for Futhark (2020)"
[chase-lev]: https://www.dre.vanderbilt.edu/~schmidt/PDF/work-stealing-dequeue.pdf "Chase and Lev: dynamic circular work-stealing deque (SPAA 2005)"
[rust-chunks]: https://doc.rust-lang.org/std/primitive.slice.html#method.chunks_mut "Rust: chunks_mut"
[rayon-chunks]: https://docs.rs/rayon/latest/rayon/slice/trait.ParallelSliceMut.html#method.par_chunks_mut "rayon: par_chunks_mut"
[rfc-3151]: https://rust-lang.github.io/rfcs/3151-scoped-threads.html "Rust RFC 3151: scoped threads"
[swift-forum]: https://forums.swift.org/t/concurrent-work-on-array/79276 "Swift forums: concurrent work on an array under Swift 6"
[dpj]: https://dl.acm.org/doi/10.1145/1640089.1640097 "Bocchino et al.: a type and effect system for Deterministic Parallel Java (OOPSLA 2009)"
[parasail-qs]: https://parasail-programming-language.blogspot.com/2010/12/parallel-quicksort-in-parasail-and.html "Taft: parallel quicksort in ParaSail, slices proven disjoint"
[omega]: https://dl.acm.org/doi/10.1145/125826.125848 "Pugh: the Omega test (Supercomputing 1991)"
