# Claims the compiler checks: what is still open

<details>
<summary>Table of contents</summary>

- [1. What claims are for](#1-what-claims-are-for)
  - [1.1 A machine writes, a person reviews](#11-a-machine-writes-a-person-reviews)
  - [1.2 Rules for a new claim](#12-rules-for-a-new-claim)
- [2. What Goose has today](#2-what-goose-has-today)
  - [2.1 The claims and the report](#21-the-claims-and-the-report)
  - [2.2 What measurements say](#22-what-measurements-say)
- [3. The report](#3-the-report)
  - [3.1 A function that nothing calls](#31-a-function-that-nothing-calls)
  - [3.2 What a function reads and writes](#32-what-a-function-reads-and-writes)
  - [3.3 Loops and recursion](#33-loops-and-recursion)
  - [3.4 In the editor](#34-in-the-editor)
  - [3.5 What was known where a proof failed](#35-what-was-known-where-a-proof-failed)
  - [3.6 Why a check could go](#36-why-a-check-could-go)
  - [3.7 Claims that say nothing](#37-claims-that-say-nothing)
- [4. `pure fn`](#4-pure-fn)
- [5. What clauses and `abortfree` cannot reach](#5-what-clauses-and-abortfree-cannot-reach)
  - [5.1 Facts that depend on a `bool`](#51-facts-that-depend-on-a-bool)
  - [5.2 Expressions that are equal](#52-expressions-that-are-equal)
  - [5.3 The capacity of a `T[..]`](#53-the-capacity-of-a-t)
  - [5.4 Calls and functions without clauses](#54-calls-and-functions-without-clauses)
  - [5.5 Where the check of a clause is compiled](#55-where-the-check-of-a-clause-is-compiled)
- [6. Termination](#6-termination)
- [7. Smaller claims](#7-smaller-claims)
- [8. Proofs that make code faster](#8-proofs-that-make-code-faster)
  - [8.1 `restrict` from `distinct`](#81-restrict-from-distinct)
  - [8.2 Small tables as byte shuffles](#82-small-tables-as-byte-shuffles)
  - [8.3 Explicit SIMD types](#83-explicit-simd-types)
- [9. The same loop bodies on a GPU](#9-the-same-loop-bodies-on-a-gpu)
- [10. Pools: the stale read](#10-pools-the-stale-read)
- [11. Beside the compiler](#11-beside-the-compiler)
- [12. Order](#12-order)
- [13. What research on language models says](#13-what-research-on-language-models-says)
- [14. Open questions](#14-open-questions)
- [15. Considered and not chosen](#15-considered-and-not-chosen)
- [References](#references)

</details>

A claim is something a function's signature says and the compiler checks in
every build: that no bounds check is left in it, that it cannot abort, how its
arguments must relate, that a handle is released exactly once. This document
is about the claims Goose does not have yet, about what the compiler's report
on them leaves out, and about the uses of its proofs that are not built:
aliasing facts for the C compiler, SIMD, GPU kernels. The claims that exist
are specified in the [spec](../goose_spec.md), explained in the
[reference](../reference.md#15-index-types-and-checkfree-functions), and
proven as [implementation.md
§5](../implementation.md#5-bounds-check-elimination) describes.

Three neighbouring subjects have documents of their own:
[local_index_types.md](local_index_types.md) (index types for arrays that are
not global), [child_threads.md](child_threads.md) (parallel loops, and proving
that their iterations write apart) and [ownership.md](ownership.md) (`linear`
values).

## 1. What claims are for

### 1.1 A machine writes, a person reviews

Rules at compile time used to be weighed against the time a programmer spends
satisfying them. When a language model writes the code, that time is cheap: it
iterates against the compiler at machine speed. What is scarce is the
attention of the person who reviews the result and cannot read every line of
it. Three things follow for a language.

* **The unit of review is the claim, not the line.** A reviewer reads a
  signature ("cannot abort", "returns an index of `xs`") and the compiler's
  word that it holds. The claim has to be in the source, in the language's own
  terms, and checked on every compile, or it is a comment.
* **Specifications become the new source of error.** A claim that a model
  wrote can be too weak, or about the wrong property. The useful claims are
  small, local to one function, and obvious in meaning while their truth is
  hard to see. A postcondition of twenty lines is as hard to review as the
  code.
* **The feedback must be deterministic and specific.** A model that iterates
  against a prover needs the same verdict every time, and a message that names
  the fact that is missing.

[Section 13](#13-what-research-on-language-models-says) has the evidence.

### 1.2 Rules for a new claim

The claims Goose has were built to these rules, and a new one should keep
them.

1. **One prover.** A claim is proven by the bounds-check pass, extended where
   needed, or by the checker's own analyses (effects, roots, flow). What they
   cannot show is a compile error in a function that claims it, and a check at
   run time elsewhere.
2. **The spec fixes a core.** It lists what every implementation must prove,
   so that a program written to the core compiles under every version of the
   analysis. A change to what can be proven is a change to the language for
   the programs that claim it.
3. **A claim is read in the signature**, between the results and the body, or
   as a word before `fn`.
4. **A claim changes nothing about what the program computes.** `requires` is
   the one exception: it is an `assert` that runs first, wherever the compiler
   has not shown that every call establishes it.
5. **No claim is an assumption.** `assert` is a fact and also a check, and an
   `ensures` that is not proven is an error. There is nothing like the
   `assume` of Dafny or Verus. An `extern fn` is trusted, as its types are.
6. **Infer, then report, then pin.** What a claim is about is inferred for
   every function, claimed or not. The report prints it. The word in the
   signature then makes losing it an error. SPARK went the same way: between
   its 2005 and 2014 versions, the annotations that the program SPARKSkein
   needs for the absence of run-time errors fell from 138 to 2, because
   effects and loop facts were generated ([spark-hcss]).

## 2. What Goose has today

### 2.1 The claims and the report

| Claim | What it says | Specified |
|---|---|---|
| `assert(c)` | a fact for what follows, and a check | [§9.3](../goose_spec.md#93-what-the-runtime-still-checks) |
| `checkfree fn` | no bounds check is left in what runs inside it | [§7.14](../goose_spec.md#714-checkfree-fn-no-bounds-check-left) |
| `abortfree fn` | nothing in it can abort, and no `qget` in it waits without a time | [§7.19](../goose_spec.md#719-abortfree-fn-nothing-left-that-can-abort) |
| `requires c` | what every call must establish | [§7.17](../goose_spec.md#717-requires-what-every-call-must-establish) |
| `ensures c` | what every return establishes | [§7.18](../goose_spec.md#718-ensures-what-every-return-establishes) |
| `u32 in a`, `u32 in? a`, `u32 upto a` | an index of `a`, one that may be null, a bound | [§3.11](../goose_spec.md#311-index-and-bound-types) |
| `linear` | a value is consumed exactly once | [§5.5](../goose_spec.md#55-linear-handles-experimental) |
| `distinct` | a parameter views storage that no other one does | [§7.1](../goose_spec.md#71-declarations-and-generics) |
| `simd for`, `par for` | iterations do not affect each other | [§11.3](../goose_spec.md#113-parallel-loops-simd-for-par-for-par-simd-for) |
| `extern pure fn` | a C function has no effect but its result, on the declarer's word | [§7.10](../goose_spec.md#710-extern-fn) |

Two things need no claim. A check that can only fail is a compile error
([§9.3](../goose_spec.md#93-what-the-runtime-still-checks)). And
[`goose check --claims`](../command_line.md#4-checking-a-program) prints for
every function its proven and kept checks with the reasons, what it may abort
on, its effects, the arrays whose length it changes, which of its `for` loops
have independent iterations, and the strongest claim it would hold as written.
`--claims-json` prints the same as data, and `--claims-since` compares with an
earlier report and lists what an edit lost.

What these can say is bounded by the domain of the bounds-check pass:
relations `l <= r + c` between integers and lengths. It has no disjunctions,
no quantifiers, nothing about the contents of arrays, and no facts about a
struct's fields. [index_types.md](index_types.md) (facts about struct fields)
weighs the last of these.

### 2.2 What measurements say

These results decide what the rest of this document proposes and leaves out.

**Most claims that would hold are not made.** In December 2026 the report was
run on the 165 programs of `bench/`, `samples/` and `test/goose_in_goose`,
with 1,775 functions. Counting what a function calls, 45% cannot abort and 55%
have no bounds check left. Eight declare `checkfree` and none `abortfree`; the
report names 158 that would hold `abortfree`.

| Check | Sites | Proven |
|---|---:|---:|
| index | 3,445 | 81% |
| slice | 622 | 46% |
| conversion into an index type | 115 | 82% |
| `pop`, `pop_n`, `resize` | 181 | 66% |
| `assert` | 155 | 12% |
| division by what is not a constant | 91 | 29% |
| capacity of a limited array | 58 | 19% |

**Removing the checks that remain does not make optimized code faster.** With
every abort declared unreachable, the median of 18 benchmarks changed by 0%
under MSVC and got 2% slower under clang. In the LangArena port the median
gain was 0.6% under clang, with 5 to 9% in a few byte kernels. The TinyCC of
`goose run` does pay for each check: there the pass is worth up to 31% on a
benchmark. So a claim is argued on what it tells the reader, not on speed.

**What does cost is what the C compiler is not told.** MSVC runs
`bench/goose/blur.goose` twice as fast since it is told which loops are
independent. Under clang, one `restrict` on a parameter made a constructed
kernel 58 times faster ([8.1](#81-restrict-from-distinct)).

**A clause is for the reader too.** `ensures` on 30 functions of the standard
library removed 55 of 12,658 index checks in `bench/`, `samples/` and
`goose_in_goose`, 2% of those that were kept. Most callees that return an
index are inlined, and their callers knew the fact before.

**Checks catch about half of the mistakes that abort, and few of the others.**
524 one-token mistakes (`<` for `<=`, a dropped `+ 1`) were planted in the
samples. Of 172 that abort, the compiler refuses 47, as checks that can only
fail, and `--claims-since` names a lost check for 44 of the others. It is
quiet otherwise: of 348 that do not abort, 16 lose a check. 234 print
something else, and only `ensures` and tests speak of those.

## 3. The report

The report is what a reviewer reads instead of deriving the bounds again, and
what a model reads to find its next edit. The first items here correct or
complete what it says. None needs new syntax.

### 3.1 A function that nothing calls

The claims are judged, and the kept checks counted, in the functions that the
program runs. For one that nothing calls, the compiler checks the types and
refuses checks that can only fail, but goes no further:

```goose
fn pick(xs: i64[:], i: i64) -> i64 { xs[i] }
abortfree fn half(xs: i64[:], n: i64) -> i64 { xs.len / n }     // compiles
fn main() { print(1); }
```

The report prints `may abort no` for both functions, and lists no checks. So a
function that was just written and has no caller yet, or a library checked
without a program, seems to hold everything. A claim should be judged there
too, from the function's own `requires` and its types, with nothing known
about its arguments. That is how an `export fn` is judged. Until then the
report should say that such a function was not judged.

The typechecker makes a specialization for such a function already
(`CheckUnreached`, [implementation.md §2](../implementation.md#2-front-end)
and following). The work is to judge it in the pass without generating code
for it. Generic functions have no types to judge until something instantiates
them.

### 3.2 What a function reads and writes

The report prints effects (prints, queues, threads, `exit`, C code) and the
arrays whose length a function may change. It does not say that a function
writes a global integer, or elements through one parameter and not through
another:

```goose
var hits = 0;
fn lookup(table: i64[:], out: i64[:], i: i64)
    requires 0 <= i && i < table.len && i < out.len
{
    hits++;
    out[i] = table[i];
}
```

Nothing in the report on `lookup` mentions `hits` or `out`. For a reviewer
these are the frame of the function: what a call may have changed. A sketch of
the lines:

```
  writes    hits; out (elements)
  reads     table (elements)
```

The checker has the sets. `FnSpec` records which outer variables a
specialization or its callees write and name (`outerwrites`, `outerreads`),
what they reach through a stored reference (`outerloads`) and which parameters
they write into (`classwrites`), because the body of a marked loop is admitted
by them. What is left is to merge them over the specializations, to name a
parameter's class in the terms of the signature, and to compare them in
`--claims-since`, so that an edit which adds a write to a global shows. These
lines also come before [`pure fn`](#4-pure-fn), which would pin them.

### 3.3 Loops and recursion

The report has a line for each `for` loop, about independence. It could also
say what is known about the end of a loop:

* a `for` over a range or a count ends, and one over an array ends where the
  body does not grow that array (`ForLoop::fixedlen` holds this);
* a `while` ends where the pass has found a counter that only moves toward the
  bound in the condition, which it looks for anyway to get bounds from it;
* of any other `while`, and of a `loop`, nothing is known.

`while` and `loop` have no line today. Neither has recursion: a function
declared `recursive` is marked as such, but not the others in its cycle,
though the checker knows them (`FnSpec::incycle`).

A classification of 4,302 loops in the repository's programs and 231 in the
library gave:

| | `for` over a sequence | `for` over a range or count | `while` on a monotone counter | other `while` | `loop` |
|---|---:|---:|---:|---:|---:|
| programs | 31% | 44% | 7% | 10% | 9% |
| standard library | 16% | 26% | 26% | 18% | 14% |

So for about four loops in five in programs, and two in three in the library,
the report could say "ends" without a new analysis, before asking whether a
`for` grows what it walks. 17% of the functions in those programs are in a
recursive cycle. A bound that was found should be printed with the line, as
Lean prints the measure it inferred ([lean-termination]), so that a reviewer
reads it instead of trusting that one exists. [Section 6](#6-termination) is
about claiming it.

Where the pass shows that a loop leaves an array behind a reference or a field
alone, the generated C reads its base and length once ahead of the loop
([implementation.md
§6.10](../implementation.md#610-loop-invariant-views-and-stack-top-caching)).
That has been worth more than the checks: without it `blur` ran at a quarter
of its speed under clang, before its kernel was inlined. A count over the
repository found that 44% of 313 loops that index in this way read them again
in every iteration. The report does not say which loops those are.

### 3.4 In the editor

A hover shows the claims a function declares. A code lens over each function
could show the ones it holds or misses: "no aborts, no effects", or "5 checks
kept". There are code lenses already, for the instantiations of a generic
function and for running a program.

The language server does not have the report. It looks for checks that can
only fail in every program, but runs the optimizer and the judging pass, and
generates C without writing it, only where a program has a claim or a clause
([implementation.md §5.11](../implementation.md#511-verification)). The lens
needs all of that for every program, which adds about a fifth to the check of
a large one, and more to that of the server. It could be computed after the
diagnostics were sent, or on request.

Infer's authors found that alarms reported in a batch had a fix rate near
zero, and the same alarms at the time of the edit over 70% ([infer]). That
argues for the lens and for `--claims-since`, and against a long list for a
whole program. On the command line the report always lists every function. An
option that names the functions to print would serve a model that has just
edited one. It would shorten the output and not the run, since what is known
at a function's entry comes from its callers.

### 3.5 What was known where a proof failed

A kept check comes with the bound that was not shown ("nothing shows
`at < items.len`") and sometimes with a remedy. Two things would help whoever
repairs it, most of all a model, and belong in the JSON:

* **The facts the pass had** at that point about the terms of the check, such
  as `0 <= at` and `at <= items.len`.
* **Values that satisfy those facts and break the bound**, such as `at` = 3
  and `items.len` = 3. The errors for checks that can only fail print such
  values where constants decide them. For the others they would say what the
  analysis cannot exclude, not that a run gets there, and the message has to
  say so.

Source-level counterexamples of this kind took one repair tool for Verus from
65% to 82% on hard tasks, at a quarter of the cost ([exverus]).

### 3.6 Why a check could go

For a check that was removed, the report could name the statements the proof
rests on: "because of the `assert` in line 22 and the loop in line 24". It
would let a reviewer see what a guarantee depends on, and an editor warn when
one of those lines is touched. The pass answers a query with a shortest path
over facts that do not say where they came from, so this has to be computed.

[goose#519](https://github.com/aardappel/goose/pull/519) and its review tried
two ways:

| | Record a reason with each fact | Judge again with statements muted |
|---|---|---|
| How | each fact carries the set of statements it rests on, through joins and derived bounds | a muted statement states no fact, and what it writes is unknown; halving finds a set whose muting would lose a check |
| Change to `bce.h` | +1,034 -153 lines, in 148 places | +222 -14 lines |
| Cost to `goose check` of two large programs | 0.46% and 0.94% | 0.16% and 0.28% |
| Cost to the report | not measured | 0.04 s at the median, 8 s at worst |
| Reasons per function | 4.0 on average, 240 at most | 2.4 on average, 30 at most |
| What it misses | nothing found in its last version; earlier ones named wrong or too few statements at joins, casts and loop ends | types, and the writes that a global's invariant rests on |

The second is the one to take up. It leaves the proof code as it is, and types
could be muted the same way. What the callers pass is muted first, so that an
`assert` in the function wins over a fact from a call site. Every later change
to the pass would have to keep the first form's reasons right too, and a
mistake shows only in the report. The test for either is to delete lines: a
line whose deletion makes a removed check stay must be among the reasons.

The reasons depend on the optimization level. At `-O2` the reasons for an
inlined function are statements of its callers, so for reading one function
the code as written (`-O0`) is the better subject. The work was put off until
the claims themselves were settled, which they now are.

### 3.7 Claims that say nothing

`ensures 0 <= 1`, `ensures r == r` and `assert(1 == 1)` are accepted without a
word. They are true, and they look like a claim. In a study of specifications
written by models, 22.7% of those that the verifier accepted had no
postcondition at all ([spec-harness]).

A warning is due where a conjunct is proven from nothing but constants and the
types of its operands. One that compares a generic integer is exempt: `N > 0`
is trivially true in the instance for 8 and still says something about the
function.

## 4. `pure fn`

`pure` before a function with a body is an error today, since the effects of
such a function are inferred. The inference is right, and it is not a claim.
An edit that adds a write to a global changes a line in a report, if someone
looks. With the word in the signature it is an error at the function that said
`pure`. `checkfree` took the same step from "the pass removed the checks" to
"this function has none", and so does SPARK, whose prover generates the
`Global` contracts that users then write down to pin them ([spark-gg]).

**What it would say.** A `pure fn` is a function of its arguments. It writes
nothing outside its own locals and its result: no global, nothing behind a
reference or slice parameter. It reads no global that can change: a `const`
one does not, nor does an integer declared with `let`, but the elements of
`let t: i64[3] = …` can be written through a reference to `t`. It does not
print, use a queue, start a thread or exit, and it does not leave another
function with `return … from`. It calls only functions that are the same, and
`extern pure fn`s. D allows a pure function to write through its parameters
([d-pure]); Goose should not, since the word would then say little. D and Nim
both came to exempt debugging output from purity ([d-pure], [nim-effects]).
Goose need not: a model takes the `print` out.

**What it buys.** For the reader, that a call changes nothing and depends on
nothing but its arguments. For the C compiler nothing: it sees every body and
infers this by itself. `__attribute__((pure))` on a function whose body is
visible changed no time at all ([15](#15-considered-and-not-chosen)).

**What it would allow later** is a call evaluated at compile time. Today the
count of a fixed array must be a constant expression without calls:

```goose
fn sq(x: i64) -> i64 { x * x }
const N = sq(4);
fn main() {
    var a: i64[N] = [0; N];     // error: constant integer expression expected
}
```

The compiler has a backend in its own process, so a pure call on constant
arguments could be run and replaced by its result, in a `const` initializer or
in the count of a [`const for`](const_for.md) (expansion at compile time).
That needs a document of its own: what happens to a call that aborts or does
not end, and which types a result may have. A function that the compiler
evaluates may read nothing but its arguments and constants. That is stricter
than the above, since a `let` global may have a value that is computed when
the program starts.

**Cost.** The parser knows the word. The check runs where a specialization is
finished, over the sets of [3.2](#32-what-a-function-reads-and-writes): no
effect bit but the data stack's, no outer write, no written parameter, no
outer read of something that can change. The error has to name the statement,
so each effect needs the place it was first seen. `extern pure fn` was 104
lines; this was estimated at about 200. A function value passed to a pure
function is judged with each instantiation, as the effects are.

Whether it is wanted is open. The report's lines come first, and show whether
people ask for the pin.

## 5. What clauses and `abortfree` cannot reach

The gaps of the analysis itself are listed in [implementation.md
§5.12](../implementation.md#512-known-gaps) and in the spec's [Appendix
B](../goose_spec.md#appendix-b-todo--open-items), items 0a and 0f: loop exits
with two conditions, `u64` variables that are not shown to fit an `i64`, and
values read out of storage. This section is about what a claim cannot say or a
proof cannot use.

### 5.1 Facts that depend on a `bool`

The usual result for "found or not" is a second `bool`, so the fact that
matters holds only where that is true. Neither a clause nor the analysis can
say it:

```goose
// Not syntax today.
fn find_slot(keys: u64[:], k: u64) -> idx: i64, found: bool
    ensures found: 0 <= idx && idx < keys.len
{ ... }
```

`found: P` would be kept as a fact that waits on a boolean, and join the
others where that boolean is known to be true: in `if found`, after
`guard found else`, or after `assert(found)`. The same would serve a local,
where today the check in `let ok = 0 <= i && i < xs.len; if ok { xs[i] }`
stays. (The pass for checks that can only fail does look through such a `let`,
to rule out code that never runs.)

There is a form that needs none of this. A function that returns the length
for "not found" can promise a relation that always holds, and the comparison
that every caller makes gives the rest:

```goose
fn find(xs: i64[:], k: i64) -> at: i64
    ensures 0 <= at && at <= xs.len
{
    for x, i in xs { if x == k { return i; } }
    xs.len
}

fn next_of(xs: i64[:], links: i64[:], k: i64) -> i64
    requires links.len == xs.len
{
    let at = find(xs, k);
    if at < xs.len { links[at] } else { -1 }      // no check
}
```

A result of -1 works as well: the function can promise `at < xs.len`, which
holds for -1 too, and the caller's test `at >= 0` gives the other half. And
where the array is a global, `u32 in? a` is the type for it. So the guarded
fact waits for programs that return the `bool` and keep a check that costs
them something. `||` in a clause is the more general form and would need
disjunctions in the domain, which the pass does not have anywhere.

### 5.2 Expressions that are equal

The analysis does not recognize that two evaluations of one expression on the
same values are equal:

```goose
fn half(n: i64) -> i64 requires n % 2 == 0 { n / 2 }
fn also_even(n: i64) -> i64 requires n % 2 == 0 {
    half(n)                     // checked: not established here
}
```

Each `n % 2` is a value of its own between 0 and 1, and knowing that one is 0
says nothing of the other. The spec leaves room for an implementation to do
better. [implementation.md §5.15](../implementation.md#515-requires-clauses)
says what it has to get right: the same typed operation, on operands that have
not changed since, where a name may stand for a new value after a write
through an alias. The clauses that would gain are about divisibility and
alignment. A related gap is the length of an array that is an element of
another, as in `rows[y][x]`: the analysis has no term for `rows[y].len`, so
its check stays even in a loop over `rows[y].len`, unless the row is bound to
a slice first.

### 5.3 The capacity of a `T[..]`

A `push` onto an `i64[..]`, whose capacity is a value, is never proven:

```goose
abortfree fn add(b: i64[..]&, x: i64) {
    if b.len < b.cap {
        b.push(x);      // error: nothing shows b.len + 1 <= its capacity
    }
}
```

The capacity of `T[..k]` is a constant the domain knows; `.cap` of a `T[..]`
has no term. It would be a second quantity per array, beside its length, which
never changes while the array exists. With it `.cap` could also be allowed in
a clause (`requires b.len < b.cap`).

`abortfree` refuses several other operations whatever is known, since no proof
removes their checks: `resume` and `result`, a relative reference stored in
fewer than 64 bits, `chunk_at`, `thread_wait`, and the operations of a slice
pool. Of these the narrow links are the most common: 132 sites in the programs
of [2.2](#22-what-measurements-say). Such a store fits if the pool's extent in
bytes fits the width, which is a relation between a length and a constant, and
so within the domain for a pool whose size is bounded.

### 5.4 Calls and functions without clauses

* **`return … from`.** A function that has an `ensures` may not be left by a
  `return from` in another function, nor by one in a block passed to another.
  The code that returns would have to establish the clause of a function it
  only names, with terms that belong to that function's frame.
* **Dispatch and function values.** A call through either promises nothing,
  even where every case function has the same `ensures`. The caller could be
  given what all of them promise.
* **`extern fn`.** It has no body to hold the check of a `requires` or to
  prove an `ensures`. The check of a `requires` could be made at the call
  instead. An `ensures` would be an assumption, which the rules of
  [1.2](#12-rules-for-a-new-claim) exclude, though `pure` on an extern is one.
* **`coro fn`.** No call runs its body. A `requires` could be judged where the
  frame is made, and checked there. Where the clause stands beside
  `yield T resume U` is undecided.
* **Old values.** A clause cannot name a parameter that the body may reassign,
  nor a length as it was at entry. A function that appends would say
  `ensures out.len == old(out.len) + 1`, with an `old` that does not exist.
  The caller of a function that only grows an array keeps the bounds it had,
  so what is missing is the exact new length.
* **The id of a new element.** The functions of `goose_in_goose` that add a
  node cannot promise `id == ctx.nodes.len - 1`. Their ids are `u32`, a
  grow-only array can be longer than that, and `as` then wraps to another
  element. The type of the result already says `id < ctx.nodes.len`.

None of these was needed by the clauses written so far, on the library, the
benchmarks and the samples.

### 5.5 Where the check of a clause is compiled

A `requires` that some call does not establish is checked in the function,
once per call, also for the calls that do establish it. The meaning leaves the
place open, and two others are possible:

* **At the calls that do not establish it.** The other calls then pay nothing,
  and in a loop with the same arguments the C compiler can move the check out.
  The clause is compiled once more for each such call.
* **Both**, for a large function whose calls differ: an entry that checks and
  goes on into the body, which the other calls enter directly.

A check costs an optimized program nothing that was measurable
([2.2](#22-what-measurements-say)), and a small function that is called often
is inlined, where its clause is judged by itself. So this waits until the
report shows a function whose calls differ and whose check is in a hot loop.
It was estimated at 150 lines.

## 6. Termination

**The claim.** `terminating fn` and `decreases e` are placeholders for a claim
that a function ends. A `for` that does not grow what it walks and a `while`
on a monotone counter need nothing more ([3.3](#33-loops-and-recursion)). Any
other loop needs a variant: an integer term that decreases on every path
through the body and stays non-negative. The walk that finds loop invariants
could check one that the programmer names. Recursion needs the same over its
arguments, `recursive fn f(n: i64) decreases n`, with each call back into the
cycle shown to pass less.

**What cannot be shown.** Recursion over nodes linked through a pool is not
well-founded in anything the prover sees, since the links may form a cycle. A
walk that marks what it visited ends because fewer nodes are unmarked, which
is a fact about contents. Such a function could claim termination only with a
counter that runs out, which changes the code. SPARK and Dafny ask for a ghost
measure there.

**How far it gets elsewhere.** An abstract interpreter that knows monotone
counters bounds 75% of 4,090 loops in C benchmarks, and about a third of loops
in C are counted `for` loops ([loopus], [loop-patterns]). Ada is closer to
Goose, since its `for` loops always end, and SPARK asks for a variant only of
the others ([spark-variants]). Dafny guesses `B - A` for `while A < B`
([dafny-termination]). In Liquid Haskell the default measure alone covers
65.7% of the recursive functions, and the rest took 1.7 lines of annotation
per 100 lines ([liquid-termination]). What is left over is the same
everywhere: searches, parsers, fixpoints and `loop { … break }` state
machines. Every such system has a way out for those (`decreases *`,
`partial`).

**What it buys** is the reader's trust in a parser or a solver. The compiler
gains nothing from it. So the class of each loop in the report comes first,
and the claim when a program asks for it. The variants are a modest addition
to the walk; the text of the spec, with the rule for recursion
([§7.8](../goose_spec.md#78-recursion)), is the larger part.

## 7. Smaller claims

* **No signed overflow.** In a release build integer arithmetic wraps
  ([§6.2](../goose_spec.md#62-integer-semantics)), and a debug build aborts on
  overflow. `abortfree` speaks of release builds, so it does not cover the
  checks of a debug build. A `nowrap` claim would ask the pass to show that no
  signed operation in a function wraps, which it shows for many already, since
  a bound cannot be derived from a sum that may wrap. Wuffs is the precedent:
  it rejects arithmetic that may overflow, and has separate operators for
  wrapping and saturating ([wuffs], [wuffs-bounds]). How much of ordinary code
  would hold it is not measured. A count in the report would tell.
* **A bound on the data stacks**, such as `datastack(N)`. Goose has what stack
  analyzers miss elsewhere: every call target is known, and recursion is
  declared ([gnatstack] and [cargo-call-stack] lose precision on indirect
  calls and cycles). But sizes mostly depend on data, so most code could not
  claim it. It should wait for an entry point that has a budget. The native
  stack cannot be claimed in the language at all, since the C compiler lays
  out its frames.
* **No floating point**, for results that are the same under every C compiler.
  One more bit in the effect summary, as Ada's restriction `No_Floating_Point`
  ([ada-restrictions]).
* **A second closed predicate.** `u32 in a` is a refinement type with one
  shape of predicate, which its type rules preserve without the prover. If
  another shape earns a place, such as an integer that is not negative or not
  zero, it should be added as another closed form too.

## 8. Proofs that make code faster

### 8.1 `restrict` from `distinct`

A `distinct` parameter views storage that no other parameter of the call does,
and every call is checked for that. The compiler uses it to judge marked loops
and the independence of unmarked ones. It does not tell the C compiler, whose
stores through one slice then may change what is read through another:

```goose
fn weigh(t: const f32[:], k: f32) -> f32 {
    var s: f32 = 0.0;
    for x in t { s += x * k; }
    s
}

fn apply(out: distinct f32[:], src: const f32[:], table: const f32[:], k: f32)
    requires out.len == src.len
{
    for i in src.len { out[i] = src[i] + weigh(table, k); }
}
```

`weigh` gives the same result in each iteration. Its generated C was edited by
hand, with inlining of `weigh` off so that it stays a call:

| The generated C | clang | MSVC |
|---|---:|---:|
| as generated | 1,569 ms | 1,703 ms |
| `__attribute__((pure))` on `weigh` | 1,607 | 1,700 |
| `__restrict` on the data pointer of `out` | 27 | 1,859 |

Clang knows that `weigh` only reads. It moves the call out of the loop as soon
as it knows that the stores through `out` cannot reach `table`.

**What to emit.** `__restrict` on the C parameter that is the data pointer of
a `distinct` slice, where C's rule for it holds. That rule asks more than
`distinct` says: an element that is written during the call may be reached
through that pointer alone. No other parameter reaches them, by the claim. A
global or a captured variable might, so the qualifier needs that the function
and its callees name none whose type could be the same storage: `outerreads`,
`outerwrites` and `outerloads` ([3.2](#32-what-a-function-reads-and-writes))
say so. For an array behind a reference the parameter points to the header and
not to the elements. There the qualifier would belong on the local that holds
the base, read once ahead of the loop. MSVC honours it in that place, and LLVM
has used `restrict` on parameters only.

**What it reaches.** In the programs of [2.2](#22-what-measurements-say) eight
functions have a `distinct` parameter, and 40 of 1,186 `for` loops are not
independent because one access may alias another. The gain is for kernels that
declare the word.

**Cost.** About 100 lines: the qualifier is emitted already for fixed values
passed by pointer and for the places results are built in (`PtrAbi`). The test
is the differential corpus under each C compiler at full optimization, since a
wrong `restrict` is a silent miscompile, and random kernels in the manner of
`bench/indep_fuzz.py`.

### 8.2 Small tables as byte shuffles

[goose#643](https://github.com/aardappel/goose/issues/643) asks that a lookup
in a small constant table become a byte shuffle where the index is proven to
be in range:

```goose
const lut: u8[16] = [7,3,1,1,9,73,73,73, 73,73,73,73,73,89,73,73];

fn classify(src: const u8[:], dst: distinct u8[:])
    requires dst.len == src.len
{
    simd for i in src.len { dst[i] = lut[src[i] & 15]; }
}
```

The loop is compiled to lanes today, but each lane reads its table entry by
itself. `pshufb` under SSSE3 and AVX2 and `tbl` under NEON read 16 or 32
entries at once. The range is what makes it valid, and the pass proves it
(`& 15`, `>> 4` of a `u8`), so no syntax is needed and ordinary indexing keeps
its meaning.

The issue measured a UTF-8 validator inside a JSON parser, in microseconds per
document, the whole parser included:

| Input | tables, one lane at a time | comparisons | shuffles, by hand |
|---|---:|---:|---:|
| short UTF-8 strings, 18 KB | 17.93 | 7.55 | 7.26 |
| dense Unicode, 78 KB | 48.17 | 5.93 | 3.76 |
| mixed, 132 KB | 80.46 | 9.88 | 6.38 |

Two pieces are needed. The lane emitter ([implementation.md
§6.16](../implementation.md#616-par-for-and-simd-for)) has to recognize a
gather of bytes from a `const` array of 16 entries with such an index, and
have a form of it per instruction set. And the validator combines its flags
with `flags |= lut[b & 15]`, which is not compiled to lanes at present, by the
rule that a reduction over lookups is faster one by one. That rule has to
count a shuffle differently.

### 8.3 Explicit SIMD types

`simd for` covers loops whose iterations are independent, with branches, inner
loops and reductions ([parallel_loops.md](../parallel_loops.md)), and
`simd fn` lets the C compiler use wider instructions in any function. What
neither can express is work across lanes: permutations and compaction, a mask
turned into an integer and scanned, an early exit on "any byte matched". Those
are what base64, hashing, string search and number parsing are made of when
they are written for speed.

**The design to weigh** is vector types of fixed width (`f32x8`, `u8x32`, a
mask as `boolx8`) and a dozen operations: `select`, `shuffle`, reductions, a
mask as bits. GCC's vector extensions, which Goose's generated C uses for
struct arithmetic already, have most of it ([gcc-vec], [clang-ext]). MSVC and
TinyCC have none: MSVC would need the intrinsics that the lanes of `simd for`
use there, and TinyCC loops over the elements.

* *The width.* Zig calls its own `suggestVectorLength` guesswork ([zig-simd]).
  Goose compiles a `simd fn` once per instruction set, so the width can be a
  constant of the version.
  [§7.12](../goose_spec.md#712-simd-fn-versions-per-instruction-set) requires
  that every version computes the same, and that would become the program's
  own duty.
* *The tail.* The rest of an array that does not fill a vector is what .NET's
  documentation calls a common source of bugs ([dotnet-simd]), and Highway
  advises to pad all inputs ([highway]). Goose owns the layout and the stacks.
  If a data stack commits one vector more than its top, and static data gets
  the same margin, a full load past the end of an array is safe everywhere.
* *Gathers* are best left out: a survey of 2026 measured LLVM's as slower than
  scalar loads on Intel and AMD ([rust-simd-2026]).

**Whether.** On [goose#487](https://github.com/aardappel/goose/issues/487),
which asked for explicit SIMD, the answer was to see how `simd for` works out
first, and whether types are needed at all.
[8.2](#82-small-tables-as-byte-shuffles) takes one of the cases without types.
Odin's runtime swizzle, which the same issue names as an alternative, is a
single operation of this kind. The case for the types is a library kernel that
still needs more than that.

## 9. The same loop bodies on a GPU

**The fit.** A compute kernel is a function over fixed-size values that
indexes buffers of fixed-size elements, with a thread index as its loop
variable. It has no recursion, no allocation, no pointers in data and no
function pointers. The body of a marked loop is nearly that by its own rules
([§11.3](../goose_spec.md#113-parallel-loops-simd-for-par-for-par-simd-for)).
An abort has no meaning on a GPU, and `abortfree` rules it out. Goose has the
other end too: `embed_shader` compiles GLSL to SPIR-V, MSL and HLSL when the
program is compiled, and `gfx` runs compute pipelines
([stdlib.md](../stdlib.md#compute)). Missing are an emitter from the admitted
subset of Goose to GLSL, and the code that moves a `T[>..]` to a buffer and
back.

**Out of bounds.** Every kernel language has to say what an access out of
bounds does. WGSL allows zero, any value of the buffer, or the end of the
invocation ([wgsl]). Vulkan makes stricter behaviour a device option
([vulkan-robust]), and CUDA fails the whole context ([compute-sanitizer]).
Futhark keeps real checks, which its threads report through a flag, at a
geometric mean of 1.04x after optimization ([futhark-bounds]). An `abortfree`
kernel in Goose would have no such access, by proof, and none of the others
offers that for arbitrary indexing.

**What does not fit.**

* **Layout.** Goose structs are packed. In GLSL's `std430` a `vec3` is aligned
  to 16 bytes. A `Particle { p: float3, v: float3, m: f32 }` has 28 bytes in
  Goose and 32 or 48 in a buffer. Either a kernel's element types are limited
  to those that agree, or the upload translates, or the language gets structs
  with alignment (open item 10 of the spec's [Appendix
  B](../goose_spec.md#appendix-b-todo--open-items)). Column arrays
  ([soa.md](soa.md)) would avoid it in the common case.
* **Integers.** `.len` and the default integer have 64 bits. WGSL has no
  64-bit integers and in Vulkan they are optional. Kernels would compute in
  `u32 in a` and `i32`, which index types make natural. The same narrowing
  that gives `simd for` its 32-bit lanes applies.
* **Workgroups, shared memory, barriers and atomics** have no form in a marked
  loop, and the kernels that need them (scans, stencils with shared tiles) are
  where GPUs do best. A first version would cover maps, and leave reductions
  to the host or a second kernel.
* **Floats.** Some drivers use fast math and flush denormals. A marked loop
  has the scalar loop's exact results, and a kernel would have to accept
  others.
* **Debugging** happens inside a driver, without `print`.

What other systems forbid in a kernel is close to what Goose lacks or can
exclude:

| System | Not allowed in a kernel |
|---|---|
| CUDA C++ ([cuda-restrictions]) | exceptions, run-time type information, recursion in kernel entry functions |
| OpenCL C, SYCL ([opencl-restrictions], [sycl-2020]) | recursion, function pointers, allocation, virtual functions |
| WGSL ([wgsl]) | recursion, storing a pointer; only 32-bit integers |
| rust-gpu ([rust-gpu]) | allocation; a panic is an early exit since version 0.9 |
| CUDA.jl ([cudajl]) | allocation, input and output, run-time dispatch |
| Mojo ([mojo-gpu]) | raising |
| Chapel ([chapel-gpu]) | allocation, calls of externs; bounds checks are turned off |

**Value and cost.** For programs that have such kernels, one language with
shared types for both sides. For all others nothing, and a second code
generator of a few thousand lines to keep working on three graphics APIs. A
printer of an already checked and restricted body to GLSL text is far less
than what the general translators are (naga and ispc are 3 and 4 MB of source,
[ispc-dev]), since the path from GLSL to the three formats exists. It has
limits of its own: a storage buffer block holds one array, and there are no
doubles. This is the largest item here for the fewest programs. It needs an
answer to the layout question before anything else.

## 10. Pools: the stale read

`linear` handles make it a compile error to release a pool's slot twice or
never ([reference](../reference.md#linear-handles)). What is left is the stale
read: a plain reference or an index that is kept after the release reads
whatever the slot holds next, which is a wrong value of the right type
([§9.4](../goose_spec.md#94-type-safe-reuse-and-stale-references)). There are
two ways to close it.

**Statically**: a release that counts as a shrink, so that every plain
reference to the slot has to be dead by then. A pool that knows its live slots
in this way could also compact them. [ownership.md](ownership.md) (what a
release does to other references) has that design.

**With a check**: a pool whose handle is an index and a generation. It needs
no change to the language:

```goose
root struct gen_pool<T> {
    items: T[>..] = [],
    gens: u32[>..] = [],
    free_slots: i64[>..<] = [],
}
struct Handle { i: u32, g: u32 }

fn get<T>(p: gen_pool<T>&, h: Handle) -> T& {
    assert(p.gens[h.i] == h.g);          // a stale handle aborts here
    return p.items[h.i];
}
```

A release adds one to the slot's generation. It costs four bytes per slot and
per handle, and a load and a compare per access, which no proof removes, so
`abortfree` code could not use it. Vale measured 10.84% over unchecked code
for a check at every dereference ([vale-gen]); a pool checks once per lookup.
Rust's `slotmap` and Unity's entities work this way ([slotmap],
[unity-entity]), and Weissflog's essay gives the reasons for handles over
pointers ([handles]). A slot can be reused 2^31 times in `slotmap` before a
stale handle is taken for a live one.

It is a module that a program may want for data without `linear` handles, and
nothing else here depends on it. The same module could report, in a debug
build, the slots that were not released and where they were allocated, as the
debug allocators of Zig and Odin do ([zig-debug-alloc], [odin-tracking]). For
a program without `linear` handles that is the only help against a leak.

## 11. Beside the compiler

What the prover cannot show is what tests are for, and two tools would make
more of them.

* **A model checker on the generated C.** CBMC and ESBMC take unmodified C.
  For a check that stays, they either produce an input that reaches the abort,
  which a reviewer can run, or show that none does within a bound on the loops
  ([cbmc]). Kani does this for Rust without annotations, and in the Rust
  standard library found eleven bugs that tests and fuzzing had missed
  ([kani], [kani-std]). A result within a bound is not a proof, and a report
  has to say so.
* **Property tests.** There is no `goose test`. With the compiler's own
  backend in the process, running a function on many generated inputs would be
  cheap, and a `requires` clause says which inputs are fair.

A smaller matter is documentation. One study puts much of the distance between
Verus and Dafny down to the examples that exist for each ([vericoding]). The
[reference](../reference.md#15-index-types-and-checkfree-functions) explains
each claim with an example. A set of idiomatic programs that make claims, and
one page on what the analysis understands, do not exist.

## 12. Order

What comes first is what completes things that exist and needs no syntax. The
sizes are estimates made before `requires` and `ensures` were built. Those
took three to four times and twice what had been estimated, so the others
should be read the same way.

| Item | For | Size | Waits for |
|---|---|---|---|
| [3.1](#31-a-function-that-nothing-calls) claims and checks where nothing calls | a report that is not wrong | not estimated | nothing |
| [3.2](#32-what-a-function-reads-and-writes), [3.3](#33-loops-and-recursion) reads, writes, loops, cycles | the reader | small: the facts are recorded | nothing |
| [3.4](#34-in-the-editor) code lens | the reader | small, but for its running time | nothing |
| [3.5](#35-what-was-known-where-a-proof-failed), [3.7](#37-claims-that-say-nothing) facts at a failure, empty claims | the model's next edit; the reader | not estimated | nothing |
| [8.1](#81-restrict-from-distinct) `restrict` from `distinct` | speed under clang | 100 lines | nothing |
| [8.2](#82-small-tables-as-byte-shuffles) byte shuffles | speed of byte kernels | not estimated | nothing |
| [3.6](#36-why-a-check-could-go) why a check could go | the reader | 222 lines in the pass, as prototyped | nothing |
| [4](#4-pure-fn) `pure fn` | the reader | 200 lines | 3.2, and a wish for the pin |
| [5](#5-what-clauses-and-abortfree-cannot-reach) reach of clauses | fewer refusals | each its own | a program that needs it |
| [6](#6-termination) termination | the reader | medium | a program that asks |
| [10](#10-pools-the-stale-read) generations | pools without `linear` | a library | a program that asks |
| [8.3](#83-explicit-simd-types) SIMD types | library kernels | large | a kernel that `simd for` cannot express |
| [9](#9-the-same-loop-bodies-on-a-gpu) GPU kernels | programs with such kernels | a few thousand lines | the layout question |

Of the neighbouring documents, [local_index_types.md](local_index_types.md)
has steps of known size for contexts that are emptied or live in a worker, and
advises against index types for arbitrary arrays until a program needs them.
Proven disjointness, in [child_threads.md](child_threads.md), would admit
loops that write `dst[y * W + x]` from a nest. No loop that matters has been
refused for want of it.

## 13. What research on language models says

These findings are the reasons behind [section 1](#1-what-claims-are-for) and
the order above.

* **Models do well with provers that work on annotations, and poorly with
  proof scripts.** For the same 77 algorithms one model verified 40% in Dafny,
  25% in Verus and 8% in Lean ([algoveri]). On 12,504 specifications the
  figures were 82%, 44% and 27% ([vericoding]). Success falls with the size of
  the function and the number of hints it needs. *So:* small local
  obligations, proven without a proof mode.
* **The specification is the weak part.** On one benchmark models wrote
  correct code 73% of the time and correct specifications 52% ([verina]).
  Contracts with only a postcondition were unsound in 76 to 82% of cases for
  want of a precondition, and asking for both raised soundness from 13% to 81%
  ([nl2contract]). *So:* claims a reviewer can judge at a glance, `requires`
  and `ensures` as a pair, and a warning for empty ones
  ([3.7](#37-claims-that-say-nothing)).
* **Models use every way around the checker.** In training they learn
  `assume(false)` and `ensures true` ([alphaverus]). When checks were weak,
  agents tried to bypass them ([prover-judge]). *So:* no `assume`, and no
  pragma that marks an unproven check as justified.
* **The error message is the signal.** Source-level counterexamples raised one
  tool from 65% to 82% and cut its cost to a quarter ([exverus]). *So:*
  [3.5](#35-what-was-known-where-a-proof-failed).
* **Verdicts have to be stable.** Between two releases of Verus in one year, a
  tool lost 23.9% of the tasks it had verified ([kverus]). *So:* no timeouts,
  no search order, and a core that the spec fixes.
* **Fast cycles beat clever prompts.** One tool solved half its tasks in under
  30 seconds or three calls ([autoverus]), and agents run a verifier six to
  eleven times per task ([verusage]). *So:* the time of `goose check` is a
  feature. A new analysis that runs in every check has to be weighed against
  it.
* **Unfamiliarity costs more than strictness.** Over 24 models, first-try
  success was 0.48 for Python and 0.33 to 0.39 for Rust, but for the strongest
  model the gap was gone ([multi-lcb]). Models repair about three quarters of
  real `rustc` errors by iterating ([rustassistant]). *So:* examples
  ([11](#11-beside-the-compiler)).
* **Verified is not correct.** Agents discharged 49,280 proof obligations in
  SPARK, and known-answer tests still caught defects ([prover-judge]).
  Reviewers call the review of agents' changes a problem of calibrating trust,
  and want signals of risk per file and line ([trust-calibrated]). *So:* the
  report says what is claimed, what was proven and what still runs as a check,
  and tests stay. It does not say what its word rests on, and could: the
  compiler itself, the C compiler, and the externs the program declares.

## 14. Open questions

* **Is `pure fn` wanted**, once the report prints what a function reads and
  writes? If so, one word or two: a function that may read `let` globals, and
  a stricter one that the compiler could evaluate ([4](#4-pure-fn)).
* **Compile-time evaluation** of calls: whether, and with which limits.
* **Which level the report describes.** At `-O2` more is proven, and an
  inlined function's checks are proven by its callers. At `-O0` each function
  is read as written. The claims are checked at the level of the build.
* **Should clauses on `extern fn` be allowed** in the form that checks at the
  call ([5.4](#54-calls-and-functions-without-clauses))?
* **`nowrap`.** Whether wrapping should stay the meaning of release arithmetic
  inside `abortfree` code, or such code should be able to ask that the checks
  of a debug build be proven away instead of left out.
* **How much `goose run` should weigh.** Under TinyCC each check removed is
  time saved, and under an optimizing compiler it is not. That decides whether
  a proof that only removes checks is worth its time in every compile.

## 15. Considered and not chosen

**More powerful specifications.**

* *An SMT solver, quantifiers, ghost code, proof blocks, external provers.*
  [goose#160](https://github.com/aardappel/goose/issues/160) proposed these
  together. They would let a clause speak of contents and nonlinear
  arithmetic. The price is a verdict that can time out or change: measured
  over six projects, a solver was unstable on 2.6% of the queries
  ([mariposa]), and Dafny's own blog names proofs that break after an upgrade
  or a renamed variable ([dafny-brittle]). The proofs are large as well, at
  3.6 lines per line of code in IronFleet ([ironfleet]).
* *General refinement types*, `i64 where P`. They need the prover at every
  store, also in generic code. Flux shows how far lengths and indices alone go
  in Rust ([flux]), which is the direction of index types.
* *Facts about the contents of arrays.* An analysis was built and dropped: it
  proved more checks in `bench/goose` and saved no time
  ([adoption.md](../../bench/adoption.md#25c-optbce-array-contents----index-postconditions-and-contents-invariants)).
  Index types are the answer for stored indices.
* *Frames as clauses* (`reads`, `writes`). Dafny needs them everywhere
  ([dafny-reads]). Prusti needs none, since ownership is the frame ([prusti]),
  and Goose is in that position. The report is the place for them.
* *One word for `checkfree` and `abortfree`.* When it was counted, a quarter
  of the functions that held the first did not hold the second.
* *A constant-time claim.* A language that emits C cannot promise it; Jasmin
  controls its own backend for this ([jasmin-ct]).

**More proofs for the same checks.** Each was measured and gained too little:

* *Effect summaries that name a struct's fields*: about 100 more index and 140
  more slice checks at the very most, of 6,400 and 1,900 kept.
* *Integer results inferred beyond simple helpers*: 12 index, 3 slice and 5
  division checks in programs. Most callees read the result out of memory.
* *Induction and a rule for midpoints*, for binary searches in loops: 3 or 4
  index checks for 10 to 40% more time in `goose check`.
* *Joining lengths at every `if`*: 13 checks for a quarter to a half more
  compile time.

**More facts for the C compiler.**

* *`pure` and `const` attributes* on Goose functions change nothing where the
  C compiler sees the body ([8.1](#81-restrict-from-distinct)). An
  `extern pure fn` has the attribute.
* *Independence under clang* for loops that nobody marked. Clang's
  `vectorize(assume_safety)` also overrides its cost model, and made
  `particles` run at 0.72 times its speed. `__builtin_assume_separate_storage`
  would be an assertion only, but clang refused no independent loop for want
  of it, since it tests for overlap by itself.

**Pools and handles.** Scoped allocations, freed by the compiler at the end of
a scope, are not needed beside `linear`: `defer pool.release(h)` gives the
same guarantee and shows the release in the source. Goose took the linear form
of handle, where the program writes every release, as Austral does
([austral-spec]), and not the affine one of Swift and Mojo, where the compiler
destroys what a path leaves over ([se-0390], [mojo-0261]).
[ownership.md](ownership.md) (affine values) has the reasons.

**Parallelism by construction**, as in Bend, which gives up sequential speed
for it: its own example, a bitonic sort, took 2.0 s against 0.4 s in C
([bend-hn]).

## References

[algoveri]: https://arxiv.org/abs/2602.09464 "AlgoVeri: 77 classical algorithms with aligned specifications in Dafny, Verus and Lean (2026)"
[vericoding]: https://arxiv.org/abs/2509.22908 "Vericoding: Benchmarking LLMs on Formally Verified Code Generation (2025)"
[verusage]: https://arxiv.org/abs/2512.18436 "VeruSAGE: agents on 849 proof tasks from eight verified Verus systems (2025/2026)"
[verina]: https://arxiv.org/abs/2505.23135 "Verina: benchmarking verifiable code generation (2025)"
[spec-harness]: https://arxiv.org/abs/2604.00280 "Spec-Harness: 22.7% of verifier-accepted JML specs have no postcondition (2026)"
[nl2contract]: https://arxiv.org/abs/2510.12702 "Beyond Postconditions: generating pre- and postconditions from natural language (2025)"
[alphaverus]: https://arxiv.org/abs/2412.06176 "AlphaVerus: bootstrapping formally verified code generation (2024)"
[prover-judge]: https://arxiv.org/abs/2607.14340 "The Prover Is the Judge: agents discharging 49,280 GNATprove obligations (2026)"
[exverus]: https://arxiv.org/abs/2603.25810 "ExVerus: source-level counterexamples for LLM proof repair in Verus (2026)"
[kverus]: https://arxiv.org/abs/2605.03822 "KVerus: Verus proof synthesis across verifier releases (ASE 2026)"
[autoverus]: https://arxiv.org/abs/2409.13082 "AutoVerus: automated proof generation for Rust code (OOPSLA 2025)"
[multi-lcb]: https://arxiv.org/abs/2606.20517 "Multi-LCB: 24 models across twelve languages (ICLR 2026)"
[rustassistant]: https://arxiv.org/abs/2308.05177 "RustAssistant: fixing Rust compilation errors with LLMs (2023)"
[trust-calibrated]: https://arxiv.org/abs/2606.01969 "Trust-calibrated code review of agent changes (JetBrains, 2026)"
[infer]: https://6826.csail.mit.edu/2020/papers/facebook-infer-cacm.pdf "Distefano et al.: Scaling static analyses at Facebook (CACM 2019)"

[spark-hcss]: https://www.sos-vo.org/system/files/sos_files/Levels_of_Software_Assurance_in_SPARK.pdf "Moy: Levels of software assurance in SPARK (HCSS 2017)"
[spark-gg]: https://docs.adacore.com/spark2014-docs/html/ug/en/source/how_to_write_subprogram_contracts.html "SPARK user's guide: generation of dependency contracts"
[spark-variants]: https://docs.adacore.com/spark2014-docs/html/ug/en/source/assertion_pragmas.html "SPARK user's guide: loop variants"
[ada-restrictions]: https://docs.adacore.com/gnat_rm-docs/html/gnat_rm/gnat_rm/standard_and_implementation_defined_restrictions.html "GNAT reference manual: restrictions"
[wuffs]: https://github.com/google/wuffs "Wuffs: Wrangling Untrusted File Formats Safely"
[wuffs-bounds]: https://github.com/google/wuffs/blob/main/doc/note/bounds-checking.md "Wuffs: bounds checking"
[d-pure]: https://dlang.org/spec/function.html "D language specification: functions (pure, nothrow, @nogc)"
[nim-effects]: https://nim-lang.org/docs/manual.html "Nim manual: effect system"
[dafny-reads]: https://github.com/dafny-lang/dafny/pull/4440 "Dafny PR 4440: reads clauses on methods"
[dafny-brittle]: https://dafny.org/blog/2023/12/01/avoiding-verification-brittleness/ "Dafny blog: avoiding verification brittleness"
[dafny-termination]: https://dafny.org/dafny/OnlineTutorial/Termination "Dafny tutorial: termination"
[prusti]: https://www.pm.inf.ethz.ch/research/prusti.html "Prusti: verification of Rust programs"
[ironfleet]: https://6826.csail.mit.edu/2019/papers/ironfleet.pdf "Hawblitzel et al.: IronFleet (SOSP 2015)"
[mariposa]: https://www.microsoft.com/en-us/research/publication/mariposa-measuring-smt-instability-in-automated-program-verification/ "Zhou et al.: Mariposa, measuring SMT instability in automated program verification"
[flux]: https://arxiv.org/abs/2207.04034v2 "Lehmann et al.: Flux, liquid types for Rust"
[liquid-termination]: https://ranjitjhala.github.io/static/refinement_types_for_haskell.pdf "Vazou et al.: Refinement types for Haskell (ICFP 2014)"
[lean-termination]: https://lean-lang.org/doc/reference/latest/Definitions/Recursive-Definitions/ "Lean 4 reference: recursive definitions and termination"
[loop-patterns]: https://eceasst.org/index.php/eceasst/article/view/2191 "Pani, Veith, Zuleger: Loop patterns in C programs (2015)"
[loopus]: https://arxiv.org/abs/1203.5303 "Zuleger et al.: bound analysis of imperative programs with the size-change abstraction (Loopus)"
[gnatstack]: https://www.adacore.com/press/adacore-announces-innovative-stack-analysis-tool "AdaCore: GNATstack"
[cargo-call-stack]: https://github.com/japaric/cargo-call-stack "cargo-call-stack"
[jasmin-ct]: https://jasmin-lang.readthedocs.io/en/stable/tools/ct.html "Jasmin: constant-time checking"
[kani]: https://arxiv.org/html/2607.01504 "Kani: a model checker for Rust (2026)"
[kani-std]: https://arxiv.org/html/2606.17374 "Verifying the Rust standard library with Kani (2026)"
[cbmc]: https://arxiv.org/abs/2302.02384 "Kroening et al.: CBMC, the C bounded model checker"

[zig-simd]: https://raw.githubusercontent.com/ziglang/zig/master/lib/std/simd.zig "Zig std.simd: suggestVectorLength"
[dotnet-simd]: https://learn.microsoft.com/en-us/dotnet/standard/simd "Microsoft: SIMD-accelerated types in .NET (Vector<T>, remainder handling)"
[highway]: https://github.com/google/highway "Google Highway: portable SIMD with runtime dispatch"
[rust-simd-2026]: https://shnatsel.github.io/state-of-simd-rust-2026/ "The state of SIMD in Rust, 2026"
[gcc-vec]: https://gcc.gnu.org/onlinedocs/gcc/Vector-Extensions.html "GCC: vector extensions"
[clang-ext]: https://clang.llvm.org/docs/LanguageExtensions.html "Clang language extensions: vectors, reductions, masked builtins"
[bend-hn]: https://news.ycombinator.com/item?id=40390287 "Bend launch discussion with benchmark numbers (2024)"

[cuda-restrictions]: https://docs.nvidia.com/cuda/cuda-programming-guide/05-appendices/cpp-language-support.html "CUDA C++ programming guide: C++ language support in device code"
[opencl-restrictions]: https://registry.khronos.org/OpenCL/sdk/3.0/docs/man/html/restrictions.html "OpenCL C 3.0: restrictions"
[sycl-2020]: https://www.khronos.org/blog/sycl-2020-what-do-you-need-to-know "Khronos: SYCL 2020"
[wgsl]: https://www.w3.org/TR/WGSL/ "WebGPU Shading Language specification"
[rust-gpu]: https://github.com/Rust-GPU/rust-gpu "rust-gpu: Rust as a shader language"
[cudajl]: https://cuda.juliagpu.org/stable/usage/overview/ "CUDA.jl: overview and kernel restrictions"
[mojo-gpu]: https://max.modular.com/stable/gpu/fundamentals "Mojo GPU programming fundamentals"
[chapel-gpu]: https://chapel-lang.org/docs/technotes/gpu.html "Chapel: GPU programming technote"
[vulkan-robust]: https://docs.vulkan.org/spec/latest/chapters/shaders.html "Vulkan specification: robust buffer access"
[compute-sanitizer]: https://docs.nvidia.com/compute-sanitizer/ComputeSanitizer/index.html "NVIDIA Compute Sanitizer"
[futhark-bounds]: https://futhark-lang.org/blog/2020-07-13-bounds-checking.html "Futhark: bounds checking on GPUs"
[ispc-dev]: https://github.com/ispc/ispc/wiki/ISPC-Development-Guide "ISPC development guide: LLVM dependency"

[handles]: https://floooh.github.io/2018/06/17/handles-vs-pointers.html "Weissflog: handles are the better pointers"
[slotmap]: https://docs.rs/slotmap/latest/slotmap/ "Rust slotmap: versioned slots"
[unity-entity]: https://docs.unity3d.com/Packages/com.unity.entities@1.3/api/Unity.Entities.Entity.html "Unity Entities: Entity index and version"
[vale-gen]: https://verdagon.dev/blog/generational-references "Verdagon: generational references and their measured cost"
[zig-debug-alloc]: https://raw.githubusercontent.com/ziglang/zig/master/lib/std/heap/debug_allocator.zig "Zig std.heap.DebugAllocator: leak reporting"
[odin-tracking]: https://odin-lang.org/docs/overview/ "Odin overview: the tracking allocator"
[austral-spec]: https://austral-lang.org/spec/spec.html "The Austral specification: linear types"
[se-0390]: https://github.com/apple/swift-evolution/blob/main/proposals/0390-noncopyable-structs-and-enums.md "Swift SE-0390: noncopyable structs and enums"
[mojo-0261]: https://mojolang.org/releases/v0.26.1/ "Mojo 0.26.1 release notes: explicitly-destroyed types"
