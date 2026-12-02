# Slices between two element references

<details>
<summary>Table of contents</summary>

- [0. Summary](#0-summary)
- [1. The gap](#1-the-gap)
- [2. The operations](#2-the-operations)
  - [2.1 `a.span(x, y)`](#21-aspanx-y)
  - [2.2 `a.span_checked(x, y)`](#22-aspan_checkedx-y)
  - [2.3 Receivers](#23-receivers)
  - [2.4 One-sided forms](#24-one-sided-forms)
- [3. Same array: what the checker proves today](#3-same-array-what-the-checker-proves-today)
- [4. The run-time check](#4-the-run-time-check)
  - [4.1 Why an address range is enough](#41-why-an-address-range-is-enough)
  - [4.2 Cost by receiver](#42-cost-by-receiver)
  - [4.3 Counting, and the slice representation](#43-counting-and-the-slice-representation)
- [5. Slice receivers: containment, not only the same array](#5-slice-receivers-containment-not-only-the-same-array)
  - [5.1 Widening](#51-widening)
  - [5.2 `within`: where a reference was drawn from](#52-within-where-a-reference-was-drawn-from)
- [6. Analyses: no worse than holding the two references](#6-analyses-no-worse-than-holding-the-two-references)
- [7. Alternatives considered](#7-alternatives-considered)
- [8. Implementation and order](#8-implementation-and-order)
- [9. Open questions](#9-open-questions)

</details>

Design note, December 2026. Nothing here is implemented, and the names are
placeholders. Every statement about what the checker proves today was
checked with small programs against master `a4b796d3`; the ones that decide
something are quoted.

## 0. Summary

* A sequential array (one with variable-size elements, spec §3.3) can be
  iterated and sliced whole, nothing else. A scan that finds where a run
  starts and ends can keep references to those two elements, but nothing
  turns them into a slice that another function could process. Sequential
  slices have the same gap: `s[x..y]` on one is an error too.
* Proposal: **`a.span(x, y)`**, the elements of `a` from `x` through `y`
  inclusive, in either order, as a `T[:]`; and **`a.span_checked(x, y)`**,
  the same with a run-time check wherever the compiler cannot prove that `x`
  and `y` are elements of `a`. Both apply to every array kind and to slices,
  and to fixed-size elements as well.
* **Order is never a static question.** Once both references are known to
  be in one array, element order is address order, so normalizing it is a
  single compare.
* **Same array is the static question.** The proof that `index_of` already
  uses answers it for the common scans: an exact root at the receiver, in
  storage that holds the element type only as that array's elements. That
  covers a named array, an array passed by reference (functions are
  specialized per root), and references loaded from `in pool` links. It does
  not cover:
  * references read out of a holder that may hold elements of several
    arrays;
  * a result that may come from several arrays;
  * an array that sits beside another value of its element type in a
    struct, which includes every array of records that each hold a list;
  * any slice receiver, since a root names an array and not the part of it
    that a slice views.
* **The run-time check is an address range test.** A `T&` points only at a
  `T`, and a `T` never contains a `T`, so the only `T`s in the element
  region of an array of `T` are its elements. The test is O(1) for
  fixed-size elements and for a grow-only sequential array, whose end is its
  data stack's top. For a finished `T[]` or a sequential slice, whose byte
  extent is not stored, the check is a walk from the start to the later of
  the two references.
* **Counting is the inherent cost.** A sequential slice is a data pointer
  and an element count, so `span` walks from `x` to `y` to count. That is
  one pass over the result, which its consumer iterates anyway. Storing a
  pointer pair instead would move the walk into `.len` and into every
  whole-slice of a `T[]`, which is worse.
* **For a slice receiver, the question is containment.** Widening a slice
  that a function was handed, by means of a reference into a neighbouring
  part of the same array, is memory-safe. It does mean a slice no longer
  bounds what a callee can reach. A path-based "drawn from" fact on
  reference variables (`within`, §5.2) proves containment for the common
  shape, where the scan and the span are in one body. The same fact also
  rescues the struct-field and records-holding-lists cases. Only `span`
  reads `within`, so losing it is never unsound. Keeping it wrongly is
  unsound, so it is restricted to paths that cannot be re-pointed.
* **Analyses.** The result is given exactly the provenance that `a[..]`
  would have. Every lifetime, store, shrink, writability and thread rule
  therefore sees a whole slice of the receiver, which is a construct that
  exists and is checked today. Compared with holding `x` and `y`, the result
  is never worse. In the proven case the roots are the same. In the checked
  case they are narrower: the receiver's alone. No specialization-key bit,
  no recursion machinery, and no BCE fact is required.
* **Order of work:** first `span` and `span_checked` with today's proof, as
  `index_of` uses it; then `within`; then the one-sided forms.

## 1. The gap

A grow-only array of variable-size elements is one block: each element's
bytes directly follow the previous one's. Nothing moves, so references into
it stay valid for as long as they can be named. A sequential slice is a data
pointer and an element count. Iteration advances the pointer by each
element's size. In the generated C:

```c
typedef struct { uint8_t *data; int64_t len; } sl_vu32_u8;   // u8[][:]
for (int64_t t12 = 0; t12 < (s_g.len); t12++, t13 += gs_size_vu32_u8(t13)) { ... }
```

Slicing anything but the whole array is rejected, because an index bound
would hide a walk:

```
error: arrays of variable-size elements can only be sliced whole ([..])
```

The shape that is missing looks like this. Everything except the marked line
compiles and runs today:

```goose
struct Event { t: i64, text: u8[varint] }

fn summarize(evs: const Event[:]) {
    var n = 0;
    for e in evs { n += e.text.len; }
    print(evs.len, " events, ", n, " bytes of text");
}

fn main() {
    var log: Event[>..] = [];
    for i in 10 { log.push(Event { t: i * 30, text: str("event ", i) }); }
    var first: Event? = null;
    var last: Event? = null;
    for e in log {
        if e.t >= 100 && e.t <= 200 { if !first { first .= e; } last .= e; }
    }
    if first { if last {
        summarize(log.span(first, last));   // proposed
    } }
}
```

The workarounds available today are all poor:

* Copy the run into a new array. This costs its bytes and an allocation, and
  the result is no longer a view of the original.
* Pass the whole array and both references to the consumer. Every consumer
  then reimplements "skip to `x`, stop after `y`", and sees the whole array.
* Keep a parallel index of links (reference §11). This allows random access
  to single elements, but still produces no view of a run.

## 2. The operations

### 2.1 `a.span(x, y)`

* `x` and `y` are `T&` for `a`'s element type `T`. They bind without `&`, as
  `index_of`'s argument does, and an optional must be narrowed first.
* The result is a `T[:]` holding the elements from `x` through `y`,
  inclusive. If `y` precedes `x`, the result runs from `y` through `x`. It is
  never empty.
* The result's writability and root are the receiver's (§6).
* `span` needs a proof that `x` and `y` are elements of `a` (§3). Without
  one, it is a compile error that says why, worded as `index_of`'s errors are,
  and that suggests `span_checked`.

Both ends are inclusive and the order does not matter, for these reasons:

* References name elements, not the boundaries between them, and no
  reference points past the last element. An inclusive pair can name every
  non-empty run, including one that ends at the last element. A half-open
  pair needs a second form to reach the end of the array.
* A scan naturally knows the last element that matched (`last .= e`). With
  a half-open end it would have to find the first element that does not
  match, and there may not be one.
* Because the order does not matter, a wrong order is not a failure mode.
  The result is the smallest run that holds both.
* An empty run comes from a scan that found nothing. Such a scan has no
  references to pass, and its caller handles that case in a branch.

### 2.2 `a.span_checked(x, y)`

`a.span_checked(x, y)` returns the same result. At run time it checks that
`x` and `y` are elements of `a`, and aborts otherwise. As with `range_index`,
a string literal as an optional third argument is the abort message. Where the
proof of §3 succeeds, the check is omitted, as `range_index` omits its own
(`Call::poolcheck`). One case is still a compile error, as it is for a slice
pool's `free_slice`: a reference rooted exactly at a different variable of the
same function, where the check could only fail.

`range_index` has a single form that checks implicitly. `span` has two names
because the cost of the check depends on the receiver (§4.2). For a finished
`T[]` or a sequential slice, the check is a walk over a prefix. Goose keeps
sequential arrays unindexable precisely so that a walk never hides behind
syntax that looks constant-time. An implicit check would be exactly that kind
of hidden walk, and it would appear whenever a refactor lost the proof. With
two names, the costly form is written out. When `span` stops compiling, that
signals that the proof was lost.

### 2.3 Receivers

`span` applies to every array kind and to every slice.

* **Fixed-size elements.** `a.span(x, y)` is
  `a[a.index_of(x) .. a.index_of(y) + 1]` with the order normalized, at O(1)
  cost. Fixed-size arrays thus get the same vocabulary. Slices of fixed-size
  elements gain a capability they lack today, since they have no `index_of`:
  `.index_of is not available on i64[:]`.
* **Limited arrays.** References into a limited array survive pops. In one
  probe, `a.index_of(r)` returned 2 after a pop had brought `a.len` down to 2.
  A span on a limited array therefore checks at creation that `y` is below the
  length, even where the roots are proven, as `a[x..y]` checks its bound. The
  check is O(1), since the elements are fixed-size.

### 2.4 One-sided forms

`a.span_from(x)` runs from `x` through the last element. `a.span_before(x)`
runs from the first element up to, but not including, `x`, and may be empty.
Together they split `a` at `x`, as `a[..i]` and `a[i..]` do. An inclusive span
can express neither without a reference to the last element, and a sequential
array finds its last element only by walking all of it. The costs differ:

* `span_before(x)` walks its own result.
* `span_from(x)` on a `T[>..]` walks from `x` to the known end, which is also
  its own result.
* `span_from(x)` on a `T[]` or a slice must find `x`'s index to subtract it
  from the count, so it walks the prefix rather than the result.

The first version does not need these forms (§8).

## 3. Same array: what the checker proves today

The proof is `RootedAtReceiver` (`typecheck_types.h`). It requires two
things:

* The reference is rooted exactly where the receiver is.
* `OneArrayOf` holds: the root's storage holds the element type only as that
  one array's elements (`ElemArrayPlaces == 1`).

A link `in pool` is rooted exactly at the pool. Functions are specialized per
root, so a callee that is given both the array and the references inherits
the proof from each caller.

The table below uses `index_of` with fixed-size elements as a stand-in for
`span`, because the two use the same proof. Roots are derived the same way
for variable-size elements. As a check, a scan's references into a
`u8[][>..]`, kept in optionals, still carry the array's root: a later
`words.clear()` is refused with `cannot clear words while first is still
used`.

| Shape | Proven | What the probe printed |
|---|---|---|
| A scan of a local array into optionals `lo`, `hi` | yes | `1..4` |
| A callee given the array by reference and the two references | yes, per caller | `3`. Given references into another array, it is an error at that instantiation: `this one is rooted at a` |
| References kept in a local holder whose stores all came from `a` | yes | `1`, the index of `marks[0]` |
| References loaded from `in pool` links | yes | `2`, the distance between the two |
| A holder holding references into two arrays | no | `it was read out of marks and may point into xs or ys` |
| A call that may return an element of either of two arrays | no | `this one's root is not known exactly, only that it outlives xs` |
| The array is a field of a struct with another field of type `T` (`struct Doc { id: i64, xs: i64[>..] }`) | no | `this one is rooted at d, which may hold i64 values outside that array` |
| The array is inside an element of another array (`p.xs` for `p` in `ps: Para[>..]`) | no | `rooted at ps, which may hold i64 values outside that array` |
| The receiver is a slice | no | `biggest(xs[2..5])` returns a reference rooted at `xs` exactly: the root names `xs`, not the part |

The last three misses matter most. An array of records that each hold a list,
such as `struct Para { words: u8[][] }` in a `Para[>..]`, is where sequential
arrays most often live. A function that takes `T[:]` is the usual consumer.
Section 5 addresses both.

Order is not in the table because it never needs a proof.

## 4. The run-time check

### 4.1 Why an address range is enough

A `T&` that lies within the element region of an array of `T` is one of its
elements, and points at that element's start. The argument has three parts:

* References never dangle and never observe their target at a wrong type
  (spec §9.1), so a `T&` points at a live `T`. References cannot point into a
  fixed-mode enum's payload (§3.8) for exactly this reason: no storage may be
  a `T` under one view and something else under another.
* No type contains itself by value (§3.4). So no `T` lies inside an element,
  and no `T` contains one. Zero-size types are never elements, so no two
  elements share an address.
* An array's element region consists of its elements, packed back to back.

So for a sequential array, the check is `begin <= x, y < end`, plus the
compare that orders `x` and `y`. Element alignment never needs a check. For
fixed-size elements, the stride test costs a remainder. `range_index` and the
slice pools already make that test (`EmitSlicePool`'s `indexof`), and it
should stay for uniformity.

### 4.2 Cost by receiver

In the table, k is the number of elements in the result.

| Receiver | Extent known in O(1) | `span` (proven) | `span_checked` (unproven) |
|---|---|---|---|
| Fixed-size elements, any kind | data, `len * stride` | O(1) | O(1): range, stride, order |
| Sequential `T[>..]` | data, and the end (its data stack's top) | O(k) walk from `x` to `y` | O(1) range test, then O(k) |
| Sequential `T[]`, sequential slice | data and count only | O(k) | a walk from the start to the later of `x` and `y`, at most `count` steps |

The O(1) test for a `T[>..]` reads its stack's top. Codegen may keep a growing
array's top in a C local (top caching), and would have to have it flushed
first, as it does before a call. A simpler first version walks from the start
for every sequential receiver, and adds the range test later as an
optimization.

### 4.3 Counting, and the slice representation

Every sequential slice today is a data pointer and an element count. Walking
from `x` to `y` produces the count. The alternatives fare worse:

* **A pointer pair (data, end).** This makes `span` O(1), but `.len` becomes a
  walk. Whole-slicing a `T[]` would also have to walk the array to find its
  end, and that coercion happens at every call that takes a `T[:]`. Both move
  a walk into places where nobody would expect one.
* **A triple (data, count, end).** This takes 24 bytes for sequential slices
  only, and `span` still needs the count.
* **Letting the scan pass the count it already has** (`a.span_n(x, n)`). This
  needs a check that `n` elements follow `x`, which is a walk unless proven.
  The proof would be a new fact about loop counters.

The walk makes one pass over the result. A sequential slice can only be
iterated, so its consumer makes that pass anyway, and `span` at most doubles
the consumer's work. Only a consumer that reads nothing but `.len`, or just
the first few elements, pays mostly for the walk.

## 5. Slice receivers: containment, not only the same array

### 5.1 Widening

For a slice receiver, a root can show that `x` and `y` are in `s`'s array,
but not that they are in `s`. That leaves two possible meanings:

* **Array-level.** `s.span(x, y)` is the run in `s`'s array, and the
  receiver only names that array. This is memory-safe: every element of the
  run is a live `T` with the same lifetime.
* **Containment.** The run must lie inside `s`.

The array-level meaning breaks slices as boundaries. A function handed `s`,
plus a reference to some other element of the same array, could reach
everything in between. Slice pools are where this bites. A pool is one array
holding many allocations, and references from one allocation into another are
the usual reason to use a pool. `mine.span(e, link_into_neighbour)` would
hand out a view that spans a neighbour's allocation and the free cells around
it. Containment is the right meaning. Under it, the checked form tests
against `s`'s own extent, which for a sequential slice is a walk of `s` from
its start (§4.2).

### 5.2 `within`: where a reference was drawn from

Most references that reach `s.span` were drawn from `s` in the same body: a
`for` binder over `s`, kept through `.=` in a reference variable or an
optional. The checker can record that fact:

* **Binders.** A `for` binder over a path P has `within = P` when P is
  stable, meaning it cannot be re-pointed while the binder lives. A stable
  path is a `let`, a parameter (parameters are `let`s: `s = s[1..]` gives
  `cannot assign to let s`), or a loop binder of an enclosing loop, followed
  by fields and no indexing. The result of `P.push(...)` also has
  `within = P`.
* **Reference variables.** A reference variable has `within = P` when every
  binding of it has `within = P`, null bindings aside. `VarDef::ref` already
  merges all the bindings. In addition, the variable must be declared inside
  the scope of every variable that P names. This second condition is what
  makes a loop binder in P sound. A reference variable declared outside
  `for p in doc` that kept an element of `p.words` would otherwise outlive
  that iteration's `p`.
* **Use.** `span` on P is proven when both `x` and `y` have `within = P`.
  Paths are compared with `SamePath`, as a `let`'s `markof` already is for
  balanced resizes.

This covers the scan and span in one body, for slice parameters:

```goose
fn summarize_window(evs: Event[:], lo: i64, hi: i64) {
    var first: Event? = null;
    var last: Event? = null;
    for e in evs { if e.t >= lo && e.t <= hi { if !first { first .= e; } last .= e; } }
    if first { if last { summarize(evs.span(first, last)); } }   // proven by within
}
```

It also covers records that hold lists (§3's `p.xs`), and arrays that sit
beside other `T` fields (`d.xs`):

```goose
struct Para { words: u8[][] }

fn main() {
    var doc: Para[>..] = [];
    doc.push(Para { words: ["the", "quick", "brown", "fox"] });
    doc.push(Para { words: ["jumps", "over"] });
    for p in doc {
        var first: u8[]? = null;
        var last: u8[]? = null;
        for w in p.words { if w.len >= 4 { if !first { first .= w; } last .= w; } }
        if first { if last { print(p.words.span(first, last)); } }   // within p.words
    }
}
```

This prints `["quick", "brown"]` and `["jumps", "over"]`. Without the `span`,
the program runs today and prints the two ends.

`span_checked` is still needed for references that crossed a call or came out
of a holder. Mapping `within` through a call would take a per-result fact,
mapped at each call as return roots are. The usual way to split the code
avoids that: the helper that scans returns the span itself, which is rooted
at its parameter's root like any slice of it.

**Soundness.** Only `span` reads `within`. If some transformation drops it, a
valid `span` becomes a compile error that suggests `span_checked`; it never
becomes wrong code. Keeping `within` wrongly would be unsound, which is why
paths are restricted to stable ones. A `var` slice can be rebound with `.=` to
another root at the same depth (§9.2's rebinding rule). A walk starting from
an element of the old array would then never reach the new one. The
[analysis inventory](analysis_inventory.md#41-root-provenance-2) warns
against patch bits on `Prov`. That warning applies here in a milder form,
since this bit is not read by any lifetime rule. Under the alternative-set
representation that the inventory recommends, `within` becomes one more
attribute of each alternative, and the set has it when every alternative
does.

## 6. Analyses: no worse than holding the two references

The result's `Val` is built the way `SliceExpr::Check` builds the value of
`a[..]`: `LValueBase`, `DerefLValue` and `SliceProvenance` on the receiver,
then `SetProv`. Every analysis that reads provenance therefore sees
`a.span(x, y)` as `a[..]`. `x` and `y` are ordinary reference arguments, which
`CheckArg` holds for the statement as it does any call's.

* **Roots and the lifetime rules** (store, return, branches, temporaries,
  holders, spec §9.2). The result is rooted at the receiver.
  * In the proven case, the receiver's root is `x`'s root (that is the
    proof), so the result carries exactly the constraints that `x` and `y`
    carried.
  * In the checked case, `x` and `y` may have inexact roots, and the result
    has only the receiver's. This narrowing is sound because the check
    established it. It is the same step as `x as (u32 in nodes)` turning an
    integer into an index.
  * For a temporary receiver, `make().span(x, y)` cannot be proven, the
    checked form aborts, and the result cannot outlive the statement in any
    case.
* **Grow-only shrinks** (§5.1). A live result blocks a shrink of the
  receiver, as a live `x` or `y` does. A result stored in a holder is
  recorded against the receiver, as a pushed `a[..]` is. No new kind of
  holder appears.
* **Grow-shrink arrays** (§5.2). These have fixed-size elements only. The
  result is a slice of a `T[>..<]`, so it may be held only in variables and
  must be dead by the next shrink, as references into the array must. The
  taint check sees the receiver's root, as it does for `a[..]`.
* **Limited arrays.** References survive pops, and so do slices: a probe
  printed `[1, 2]` from a slice after a pop had reduced the length to 1. A
  span checks `y` against the length when it is made (§2.3), as `a[x..y]` does.
* **Writability.** The result is as writable as the receiver, not as `x` or
  `y`. A `const` reference combined with a writable receiver gives a writable
  slice. That is no loophole: iterating the writable receiver already reaches
  those elements writably. A writable reference combined with a `const`
  receiver gives a `const` slice.
* **Relative references.** `span` copies nothing. Self-relative links inside
  elements are unaffected, and `append` refuses to copy them from a span as
  from any slice.
* **Specialization keys and recursion.** The first version adds no key bit.
  The proof is `index_of`'s, and the exactness of class roots it relies on
  (`RootArg::onearray`, `SettleParamRootExactness`) is already keyed, and
  settled when a cycle closes. `within` applies within one body and adds no
  key bit either.
* **Construction and evaluation order.** `log.push(make(log.span(x, y)))`
  reads `log` while a new element is being built in it. That is allowed, as
  reading `log[..]` there is: §1.3(4) forbids growth during construction, not
  reads. Indexing samples the receiver's extent before evaluating its bounds
  (implementation notes, evaluation order). For `span`, sampling after `x`
  and `y` is better, so that `a.span(x, a.push(v))` judges the new element
  against the grown array. A grow-only array moves nothing, so the result
  is valid either way.
* **BCE.** Nothing is required. A span with fixed-size elements is never
  empty, which is a fact BCE could use (`s[0]` then needs no check).
  Sequential slices are never indexed.
* **Codegen.** The O(1) range test for a `T[>..]` reads the stack's top
  (§4.2). Nothing else is new.
* **Threads.** The result is a slice like any other, so the `par for`,
  `chunk` and worker rules apply to it unchanged.
* **`checkfree`.** The abort in `span_checked` is not a bounds check, so it
  may remain in a `checkfree` function, as `range_index` and `assert` may.

Where `span` can be worse than holding the references is cost (§4.3), not any
analysis.

## 7. Alternatives considered

* **References as slice bounds, `a[x..y]`.** References are transparent, so
  for integer elements `xs[r1..r2]` already means indices read through `r1`
  and `r2`. Element bounds need a spelling of their own, such as a member like
  `index_of`.
* **One implicit form, as `range_index` has.** Rejected in §2.2.
* **Array-level meaning on slices.** Rejected in §5.1.
* **Pointer-pair sequential slices.** Rejected in §4.3.
* **Suffix cursors.** Let a sequential slice drop its first element in O(1)
  (`s.rest`). A scan then holds the suffix where the run starts and the
  suffix after the run ends, and the run is the first `from.len - to.len`
  elements of `from`. That is always memory-safe, since it is a prefix of
  `from` whatever `to` is. It is O(1) and needs no proof. But it is silently
  wrong when `to` is not a suffix of `from`, and checking that takes the same
  walk. It also does not serve the shape asked about, references kept by a
  scan. `s.first` and `s.rest` are still worth having for parsers, separately.
* **A checked cast, `a.element(r)`.** This would re-root `r` exactly at `a`,
  aborting otherwise, so that `a.span(a.element(x), a.element(y))` and
  `a.index_of(a.element(r))` compose. `index_of` would gain its missing
  checked form. On a slice, though, a root cannot express containment, and
  `span_checked` finds both references in one walk where two casts take two.
  It may still be worth adding for `index_of`.

## 8. Implementation and order

**v1: `span` and `span_checked`, with today's proof.**

* `builtins.h`: add `B_SPAN` and `B_SPAN_CHECKED` as members on every array
  kind and on slices. Each takes two references, and `span_checked` takes an
  optional literal message.
* `typecheck_builtins.h`:
  * Bind the arguments as `index_of` does (`AutoRef`), and require `T&` of
    the element type.
  * On arrays, `span` calls `CheckRootedAtReceiver`, and `span_checked` sets
    `poolcheck = !RootedAtReceiver(...)`. On slices, `span` is an error that
    suggests `span_checked`.
  * Build the result's `Val` as `SliceExpr::Check` does.
* `codegen_builtins.h`:
  * Fixed-size elements: offsets as in `EmitSlicePool`'s `indexof`, then
    order and count.
  * Sequential elements: a compare and swap, then a counting walk with
    `gs_size_*`.
  * Checked sequential: a walk from the start, bounded by the count, that
    finds both references; it aborts with a new `GS_E_*` code or the message.
* Documentation: the members table in reference §5, reference §7, and spec
  §3.3 and §3.10.
* Tests:
  * an `errors_tc` fixture for each unproven shape in §3's table;
  * run-time aborts for references into another array and outside a slice;
  * sequential and fixed-size elements, both orders, `x == y`;
  * a limited array after a pop;
  * a span kept alive across a `clear`, which must be refused.

**v2: `within`.** Binders, reference variables and `SamePath`, as in §5.2,
with fixtures for the loop-binder scope rule and for re-pointing a `var`
slice.

**v3: `span_from` and `span_before`**, if use shows a need for them.

## 9. Open questions

* Names: `span` and `span_checked`, or `between`. `span` is short, and
  is not taken in the standard library.
* Should `span` on fixed-size elements fall back silently to its O(1) check,
  since there the cost is never a walk? Uniformity argues against it: one
  rule for every receiver.
* Should `within` be mapped through results, so that a scanning helper can
  return references rather than the span?
* Should a span on a limited array be allowed past the length, since slices
  already outlive pops? This note says no, to match `a[x..y]`.
* `index_of` on slices of fixed-size elements, which `within` would make
  provable in the same way.
