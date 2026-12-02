# Slices between element references

<details>
<summary>Table of contents</summary>

- [0. Summary](#0-summary)
- [1. The gap](#1-the-gap)
- [2. The operations](#2-the-operations)
  - [2.1 Names](#21-names)
  - [2.2 What each one returns](#22-what-each-one-returns)
  - [2.3 Proven, and constant-time, or an error](#23-proven-and-constant-time-or-an-error)
  - [2.4 Receivers](#24-receivers)
- [3. The proof](#3-the-proof)
  - [3.1 What roots prove today](#31-what-roots-prove-today)
  - [3.2 Slice receivers need containment](#32-slice-receivers-need-containment)
  - [3.3 `within`: where a reference was drawn from](#33-within-where-a-reference-was-drawn-from)
  - [3.4 Which proof each receiver takes](#34-which-proof-each-receiver-takes)
- [4. The cost: positions instead of walks](#4-the-cost-positions-instead-of-walks)
  - [4.1 Why a sequential span would walk](#41-why-a-sequential-span-would-walk)
  - [4.2 The hidden index](#42-the-hidden-index)
- [5. Is a run-time check ever required?](#5-is-a-run-time-check-ever-required)
- [6. Analyses: no worse than holding the references](#6-analyses-no-worse-than-holding-the-references)
- [7. Alternatives considered](#7-alternatives-considered)
- [8. Implementation](#8-implementation)
- [9. Open questions](#9-open-questions)
- [10. Alternative: cut the run from the scan's own cursor](#10-alternative-cut-the-run-from-the-scans-own-cursor)
  - [10.1 A suffix is a reference that knows what follows it](#101-a-suffix-is-a-reference-that-knows-what-follows-it)
  - [10.2 Two relaxations of slicing](#102-two-relaxations-of-slicing)
  - [10.3 Why not an `extend(e)` that checks adjacency](#103-why-not-an-extende-that-checks-adjacency)
  - [10.4 The two designs side by side](#104-the-two-designs-side-by-side)
  - [10.5 Recommendation](#105-recommendation)

</details>

Design note, December 2026. Nothing here is implemented. Every statement
about what the checker proves today was checked with small programs against
master `a4b796d3`; the ones that decide something are quoted.

## 0. Summary

* **Review update.** §10 proposes a smaller design, which this note now
  recommends. The scan captures a slice rather than a reference: the loop's
  own cursor, at the element where the run starts. The run is then a prefix
  of that slice, cut by a count. Nothing needs proving and nothing is hidden.
  The surface is two relaxations of slicing on sequential arrays, with no new
  operations. Sections 1 to 9 describe the reference-based design that §10 is
  weighed against.
* A sequential array (one with variable-size elements, spec §3.3) can be
  iterated and sliced whole, nothing else. A scan can keep references to the
  elements where a run starts and ends, but nothing turns them into a slice
  for another function to process. Sequential slices have the same gap.
* The proposal is three members, all named `span_…`:
  * **`a.span_covering(x, y)`**: `x` through `y`, inclusive, in either order.
  * **`a.span_from(x)`**: `x` through the last element.
  * **`a.span_before(x)`**: the first element up to, but not including, `x`.

  The last two split `a` at `x`. All three work on every array kind and on
  slices, and on fixed-size elements too.
* **They are proven and constant-time, or they are an error.** There is no
  run-time checked form, and no form that walks. Proving a run that a scan has
  just found by walking it again would double the scan's work for nothing.
  §5 looks for a case that really needs a run-time check, and finds none
  that storing the slice, or indices, would not serve better.
* **Order needs no proof.** Once two references are known to be in one
  array, element order is index order or address order, so normalizing it is
  a single compare.
* **Same array, and containment for a slice, are the proof.**
  * For fixed-size elements, the existing proof behind `index_of` covers array
    receivers: an exact root at the receiver, in storage that holds the
    element type only as that array's elements.
  * That proof misses four shapes: an array beside another value of its
    element type, so every array of records that each hold a list; holders
    of several arrays' elements; results that may come from several arrays;
    and every slice receiver. A root names an array, not the part of it that
    a slice views.
  * A new fact, **`within`**, covers the shape that matters: references
    drawn by a `for` over a stable path P, kept in local reference variables,
    and spanned in the same body. Only these operations read it, so losing it
    can never be unsound; it only produces an error.
* **No walk for variable-size elements either.** A sequential slice is a
  data pointer and an element count, so a span would have to walk to count
  its elements. A reference variable that `within` covers instead carries a
  hidden index: the `for` loop's own counter, copied at each binding. That
  is the one integer move a program makes today when it keeps an index beside
  a reference, as in `fi = i`, which compiles to `fi_g = i_g;`. Every span
  then costs O(1). A sequential reference proven only by roots has no index,
  so spanning it would need a walk, and is an error.
* **Analyses.** The result has exactly the provenance that `a[..]` would
  have. Every lifetime, store, shrink, writability and thread rule therefore
  sees a whole slice of the receiver, which exists and is checked today. Its
  roots are the references' own, so it is never worse than holding them. The
  hidden index is an ordinary integer variable. No specialization-key bit,
  recursion machinery or BCE fact is needed.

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

This is the missing shape. Everything except the marked line compiles and
runs today:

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
        summarize(log.span_covering(first, last));   // proposed
    } }
}
```

Today's workarounds are all poor:

* Copy the run into a new array. That costs the run's bytes and an
  allocation, and the copy is no longer a view.
* Pass the whole array and both references to the consumer. Every consumer
  then reimplements "skip to `x`, stop after `y`", and sees the whole array.
* Keep a parallel index of links (reference §11). That gives random access
  to single elements, but still no view of a run.

## 2. The operations

### 2.1 Names

The operations are niche, and they are builtin members, so they share one
prefix: `span_`. That keeps them together in completion and in the
reference's members table. They also keep out of the way of names that a
program or the standard library may want for something else.

* **`span_from(x)`** and **`span_before(x)`** read as the split that
  `a[i..]` and `a[..i]` are.
* **`span_covering(x, y)`** is the two-reference form. "Covering" says both
  of its properties: the two ends are included, and the order of the
  arguments does not matter, since the result is the smallest run that
  covers both. The alternatives each lose one of these properties:
  * `span_between` reads well, but suggests that the ends are excluded.
  * `span_refs` and `span_range` describe the arguments, not the result.
  * `span_through` and `span_to` imply an order.

### 2.2 What each one returns

`x` and `y` are `T&`, where `T` is the receiver's element type. They bind
without `&`, as `index_of`'s argument does, and an optional must be narrowed
first. The result is a `T[:]` of the receiver, with the receiver's
writability and roots (§6).

| Member | Result | Empty? |
|---|---|---|
| `a.span_covering(x, y)` | `x` through `y`, or `y` through `x` if `y` comes first | never |
| `a.span_from(x)` | `x` through the last element of `a` as it is now | never |
| `a.span_before(x)` | the first element of `a` up to, not including, `x` | when `x` is the first |

`span_covering` includes both ends because references name elements, not
the boundaries between them, and no reference points past the last element.
A scan also naturally knows the last element that matched (`last .= e`).
With an excluded end, it would have to find the first element that does not
match, which may not exist. `span_from` and `span_before` cover the two cases
that an inclusive pair cannot express without a reference to the array's
last element. A sequential array can only find its last element by walking
all of it.

For fixed-size elements these are spellings of slicing that already exists.
`a.span_covering(x, y)` is `a[i..j + 1]`, where `i` and `j` are the ordered
`index_of`s. `a.span_from(x)` is `a[i..]`, and `a.span_before(x)` is
`a[..i]`.

### 2.3 Proven, and constant-time, or an error

Each operation needs a compile-time proof that its references are elements
of the receiver, and that they lie inside it when the receiver is a slice
(§3). It also needs a way to know their positions without walking (§4). When
the compiler has neither, the call is an error. The error is worded as
`index_of`'s errors are: it names the reference, where it was bound, and
what was missing.

A function that pays for a walk should be able to see it in its own text. So
there is no run-time checked form, and no form that walks. A run-time check
would be a walk anyway for most sequential receivers (§5). Where the proof is
missing, the error is the signal. The usual fix is to make the span where the
scan ran. The explicit fix is to scan again, so that the references gain a
position, which states the walk's cost in the program.

### 2.4 Receivers

The operations apply to every array kind and to every slice.

* **Fixed-size elements.** Positions are offsets divided by the stride, so
  every proven span is O(1). Slices of fixed-size elements gain something
  they lack today: they have no `index_of` (`.index_of is not available on
  i64[:]`).
* **Limited arrays.** References into a limited array survive pops. In one
  probe, `a.index_of(r)` returned 2 after a pop had brought `a.len` down to
  2. A span on a limited array therefore checks the position against the
  length, as `a[x..y]` checks its bound. That is an ordinary bounds check,
  which BCE removes or `checkfree` reports, and not a check of provenance.

## 3. The proof

### 3.1 What roots prove today

`index_of`'s proof is `RootedAtReceiver` (`typecheck_types.h`). It requires
two things:

* The reference is rooted exactly where the receiver is.
* `OneArrayOf` holds: the root's storage holds the element type only as that
  one array's elements (`ElemArrayPlaces == 1`).

A link `in pool` is rooted exactly at the pool. Functions are specialized per
root, so a callee given both the array and the references inherits the proof
from each caller.

The table below uses `index_of` on fixed-size elements, because the two use
the same proof. Roots are derived the same way for variable-size elements.
For example, a scan's references into a `u8[][>..]`, kept in optionals,
carry the array's root: a later `words.clear()` is refused with `cannot
clear words while first is still used`.

| Shape | Proven by roots | What the probe printed |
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

### 3.2 Slice receivers need containment

For a slice receiver, a root can show that the references are in `s`'s
array, but not that they are in `s`. Treating the receiver as merely naming
the array would be memory-safe: every element of the run is a live `T` with
the same lifetime. It would break slices as boundaries, though. A function
handed `s`, plus a reference to some other element of the same array, could
reach everything in between.

Slice pools are where this bites. A pool is one array holding many
allocations, and links from one allocation into another are the usual reason
to use a pool. `mine.span_covering(e, link_into_neighbour)` would hand out a
view across a neighbour's allocation and the free cells around it. So a
span's result lies inside its receiver, and for a slice receiver the proof
has to show that.

### 3.3 `within`: where a reference was drawn from

Most references that reach a span were drawn from the receiver in the same
body: by a `for` binder over it, then kept through `.=` in a reference
variable or an optional. The checker records that fact:

* **Stable paths.** A stable path P is something that cannot be re-pointed
  while what was drawn from it lives: a `let`, a parameter (parameters are
  `let`s: `s = s[1..]` gives `cannot assign to let s`), or the binder of an
  enclosing loop, followed by fields and no indexing.
* **Sources.** These have `within = P`:
  * a `for` binder over P;
  * the result of `P.push(...)`;
  * for fixed-size elements, `P[i]`.
* **Reference variables.** A reference variable has `within = P` when every
  binding of it has `within = P`, null bindings aside. `VarDef::ref` already
  merges all the bindings. In addition, the variable must be declared inside
  the scope of every variable that P names. That second condition makes a
  loop binder in P sound: a variable declared outside `for p in doc` that
  kept an element of `p.words` would outlive that iteration's `p`.
* **What does not carry it.** A binding inside a nested function or a
  trailing block, a store into a holder, and a call boundary all drop
  `within`.
* **Use.** A span on P is proven when its references have `within = P`.
  Paths are compared with `SamePath`, as a `let`'s `markof` already is for
  balanced resizes.

This covers a scan and a span in one body, for a slice parameter:

```goose
fn summarize_window(evs: Event[:], lo: i64, hi: i64) {
    var first: Event? = null;
    var last: Event? = null;
    for e in evs { if e.t >= lo && e.t <= hi { if !first { first .= e; } last .= e; } }
    if first { if last { summarize(evs.span_covering(first, last)); } }
}
```

It also covers records that hold lists, and arrays that sit beside other `T`
fields:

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
        if first { if last { print(p.words.span_covering(first, last)); } }
    }
}
```

This prints `["quick", "brown"]` and `["jumps", "over"]`. Without the span,
the program runs today and prints the two ends.

A scan split into a helper does not need `within` to cross the call. The
helper that scans returns the span itself, which is rooted at its parameter's
root like any slice of it.

**Soundness.** Only the span operations read `within`. A transformation that
drops it turns a valid span into an error, never into wrong code. Keeping it
wrongly would be unsound, which is why paths must be stable. A `var` slice
can be rebound with `.=` to another root at the same depth (§9.2's rebinding
rule), and a position drawn from the old view means nothing in the new one.
The [analysis inventory](analysis_inventory.md#41-root-provenance-2) warns
against patch bits on `Prov`. That warning applies here in its mild form,
since no lifetime rule reads this bit. Under the alternative-set
representation that the inventory recommends, `within` becomes one more
attribute of each alternative, true of the set when it is true of every
alternative.

### 3.4 Which proof each receiver takes

| Receiver | Proven by | Position from |
|---|---|---|
| Array, fixed-size elements | roots (3.1) or `within` | offset ÷ stride |
| Slice, fixed-size elements | `within` | offset ÷ stride, from the slice's start |
| Array or slice, variable-size elements | `within` | the hidden index (4.2) |

A sequential reference proven by roots alone, such as one loaded from an
`in pool` link or passed into a callee, is in the right array but has no
position. Spanning it would need a walk, so it is an error (§2.3).

## 4. The cost: positions instead of walks

### 4.1 Why a sequential span would walk

A sequential slice is `(data, count)`. A span knows its first element's
address, which is a reference, but its count is the difference of two
positions, and a reference into a sequential array does not know its
position. Finding the position means walking from the start, or from one
end to the other. Storing a pointer pair `(data, end)` instead would make
spans O(1), but it moves the walk elsewhere: `.len` becomes a walk, and
whole-slicing a `T[]` has to walk to find the array's end. That coercion
happens at every call that takes a `T[:]`, so the representation stays as it
is.

### 4.2 The hidden index

Every source of `within` knows a position when it binds:

* a `for` binder's position is the loop's counter;
* `P.push(...)`'s result is at `P.len` before the push;
* a fixed-size `P[i]` is at `i`.

When a span uses a reference variable whose `within` is P, the compiler keeps
an integer beside it. At every binding it copies that position, either from
the source or from the other reference variable bound to it. This is what a
program does by hand today, and it costs one move per binding:

```goose
for w, i in ws { if w.len >= 4 && !first { first .= w; fi = i; } }
```

```c
fi_g = i_g;
```

The checker can make it exactly that: an index binder added to the `for` (the
existing `for x, i in xs` form), and an integer variable assigned after each
`.=`. The optimizer and codegen then see ordinary code, and drop the integer
wherever no span reads it. With the index known, every operation is O(1):

| Operation | Data | Count |
|---|---|---|
| `span_covering(x, y)` | the earlier of `x`, `y` | `abs(iy - ix) + 1` |
| `span_from(x)` | `x` | `P.len - ix` |
| `span_before(x)` | `P`'s data | `ix` |

`P.len` is read when the span is made, so `span_from` on a grow-only array
includes elements pushed after the scan. Reaching `P`'s data is the cost of
the path itself. For a field after a variable-size field, reaching it is a
walk that `for w in d.tags` already paid; that is the existing cost of field
access, not something the span adds.

## 5. Is a run-time check ever required?

Neither proof applies only when the references reach the span through a
holder or across a call, rather than through local reference variables. They
are not passed as the slice itself in that case, because the range was not
yet complete when they were stored, or because its ends are edited one at a
time. Going through the shapes in turn:

* **Scan, then span, in one body.** `within` proves it, at O(1). No check is
  ever needed.
* **Scan in a helper, span in the caller.** The helper returns the span.
* **Ends stored in a holder, where only one array of that element type is in
  scope.** Roots prove them (`D2` in §3.1: the read-back root is exact). For
  fixed-size elements this is fine. For sequential elements the stored
  reference has lost its position, so the span would have to walk. That is a
  walk to count, not to prove, but it is still a walk, and the rule rejects
  it.
* **Ends stored in a holder that may hold several arrays' elements.** This
  is the only case where the array itself is known only at run time.

For **variable-size elements**, a run-time check cannot avoid walking, whatever
the example:

* A `T[]` or a sequential slice does not store where its bytes end, so a check
  walks from the start to the later reference.
* A `T[>..]` could test the address range in O(1), since its end is its data
  stack's top. The count still has to be walked.

So under the no-walk rule there is no checked form for sequential receivers
to have.

For **fixed-size elements** the check would be O(1): an address range, a
stride, and order. The address range is enough because a `T&` points only at
a `T`, and no `T` contains a `T` (spec §3.4). The only `T`s in an
array of `T`'s element region are therefore its elements. In the case where
it must be used, though, the ends come from storage that may hold several
arrays. Such a program also has to know which array each pair belongs to, so
it stores an array identity and two integers. Those integers slice with
`a[i..j]`, which is already bounds-checked. Indices are the better design
there, not stored references.

The case that comes closest is a trace recorder whose regions open in one
call and close in a later one, with begin and end events pushed into a single
`Event[>..]` log. The begin reference has to be stored between the calls,
since there is no complete run to store as a slice yet. Roots prove it is in
the log. But it has lost its position, so a sequential span would walk the
region. v1 rejects that. The program can store the begin index as an integer,
and at the end re-find the element with `for x, i in log`, which gives it a
position. That writes the walk into the program, where it can be seen.

If this pattern turns out to be common, the fix is to let the position
survive storage, rather than to check at run time. One option is a link type
that stores an offset and an index together (§9).

**Conclusion:** v1 has no run-time checked form. A fixed-size-only one can
be added later, at O(1), if stored references into several arrays turn out
to be common. A checked `index_of` would be the more general form of it,
since it composes with ordinary slicing.

## 6. Analyses: no worse than holding the references

The result's `Val` is built the way `SliceExpr::Check` builds the value of
`a[..]`: `LValueBase`, `DerefLValue` and `SliceProvenance` on the receiver,
then `SetProv`. Every analysis that reads provenance therefore sees a span as
`a[..]`. The references are ordinary arguments, held for the statement by
`CheckArg` as any call's references are.

* **Roots and the lifetime rules** (store, return, branches, temporaries,
  holders, spec §9.2). The result is rooted at the receiver, and the proof
  says the references are rooted there too. The result therefore carries
  exactly the constraints the references carried. A temporary receiver
  (`make().span_from(x)`) cannot be proven, since nothing drawn from it
  outlives its statement.
* **Grow-only shrinks** (§5.1). A live result blocks a shrink of the
  receiver, as a live reference does. A result stored in a holder is recorded
  against the receiver, as a pushed `a[..]` is. No new kind of holder
  appears.
* **Grow-shrink arrays** (§5.2). These have fixed-size elements only. The
  result is a slice of a `T[>..<]`, so it may be held only in variables and
  must be dead by the next shrink, as references into the array must be. The
  taint check sees the receiver's root.
* **Limited arrays.** References survive pops, and so do slices: a probe
  printed `[1, 2]` from a slice after a pop had reduced the length to 1. A
  span bounds-checks its position against the length when it is made (§2.4).
* **Writability.** The result is as writable as the receiver. A `const`
  reference combined with a writable receiver gives a writable slice. That is
  no loophole, since iterating the receiver already reaches those elements
  writably.
* **Relative references.** A span copies nothing. `append` refuses to copy
  self-relative links from a span, as it does from any slice.
* **The hidden index.** It is an ordinary integer variable. It is assigned
  where the reference variable is bound, and read where the span is made. No
  analysis needs to know where it came from.
* **Specialization keys and recursion.** No key bit is added. The roots proof
  is `index_of`'s, and the exactness of class roots it relies on
  (`RootArg::onearray`, `SettleParamRootExactness`) is already keyed and
  settled when a cycle closes. `within` and the hidden index belong to a
  single body.
* **Construction and evaluation order.** `log.push(make(log.span_from(x)))`
  reads `log` while a new element is being built in it. That is allowed, as
  reading `log[..]` there is: §1.3(4) forbids growth during construction, not
  reads. `span_from` reads `P.len` after evaluating `x`.
* **BCE.** Nothing is required. A non-empty span of fixed-size elements is a
  fact BCE could use (`s[0]` then needs no check). The limited-array bound
  check is an ordinary bounds check.
* **Threads.** The result is a slice like any other, so the `par for`,
  `chunk` and worker rules apply to it unchanged.

## 7. Alternatives considered

* **References as slice bounds, `a[x..y]`.** References are transparent, so
  for integer elements `xs[r1..r2]` already means indices read through `r1`
  and `r2`. Element bounds need a spelling of their own.
* **One name, with a check chosen by the compiler**, as `range_index` does.
  Rejected: the cost would depend on whether a proof happened to survive a
  refactor.
* **A run-time checked twin**, `span_checked`. Rejected for v1 in §5.
* **A walking form for references proven by roots alone.** Rejected in §2.3.
* **A receiver that only names the array** (array-level spans on slices).
  Rejected in §3.2.
* **Pointer-pair sequential slices.** Rejected in §4.1.
* **Suffix cursors.** Let a sequential slice drop its first element in O(1)
  (`s.rest`). The run is then the first `from.len - to.len` elements of
  `from`, where `from` and `to` are suffixes the scan kept. This is always
  memory-safe and O(1), but silently wrong when `to` is not a suffix of
  `from`. It also does not serve references kept by a scan. `s.first` and
  `s.rest` may still be worth having for parsers, separately.

## 8. Implementation

v1 consists of all three operations, with both proofs and the hidden index.

* **`builtins.h`.** Add `B_SPAN_COVERING`, `B_SPAN_FROM` and `B_SPAN_BEFORE`,
  members on every array kind and on slices.
* **The checker.**
  * Bind the arguments as `index_of` does (`AutoRef`), and require `T&` of
    the element type.
  * For fixed-size elements on an array, try `RootedAtReceiver`.
  * Otherwise, require `within` to be the receiver's path.
  * On failure, report what was missing, as `CheckRootedAtReceiver` does.
  * Build the result's `Val` as `SliceExpr::Check` does.
  * Track `within` on binders, on `push` results and on reference
    variables, with the scope rule of §3.3.
* **The hidden index.** After the body is checked, for each reference
  variable that a span used with a sequential receiver:
  * add an index binder to the `for` loops it was bound from, unless one
    exists already;
  * add an integer variable, assigned after each of its bindings.

  This is a rewrite in the tree, so the optimizer, BCE and codegen need
  nothing new.
* **Codegen.** Fixed-size elements: offsets, as `EmitSlicePool`'s `indexof`
  computes them. Sequential elements: the table in §4.2. A limited array also
  gets its bounds check.
* **Documentation.** The members table in reference §5, reference §7, and
  spec §3.3 and §3.10.
* **Tests.**
  * Each shape in §3.1's table, for fixed-size and sequential elements.
  * `within` through optionals, `.=` copies, loop binders in the path, and a
    variable declared outside the loop that would outlive `p`.
  * Errors for a re-pointable path, for a holder, for a call boundary, and
    for a sequential reference proven only by roots.
  * Both orders, `x == y`, `span_before` of the first element (empty), and
    `span_from` after further pushes.
  * A limited array after a pop.
  * A span kept alive across a `clear`, which must be refused.

## 9. Open questions

* **Names.** `span_covering` against `span_between`.
* **Should `within` be mapped through results**, so that a helper could
  return references rather than the span? That would need a fact per result,
  mapped at each call as return roots are.
* **A link type that keeps a position**, such as `T&<u32 in log, at>`. It
  would store an offset and an index, so that stored sequential references
  could be spanned without a walk. This is only worth doing if §5's trace
  recorder shape proves common.
* **`index_of` on slices of fixed-size elements**, which `within` would make
  provable in the same way.

## 10. Alternative: cut the run from the scan's own cursor

This section was written after reviewing sections 1 to 9. The hidden index
of §4.2 is the compiler keeping a position that the program could have kept
itself. That works, but it is machinery built for a single feature: a
data-flow fact over reference variables, plus synthesized variables. This
section turns the problem around. The scan captures a slice instead of a
reference, and then nothing has to be proven.

### 10.1 A suffix is a reference that knows what follows it

With a slice stored as `(data, count)`, one cut is cheap and the other is
expensive:

* A prefix `s[..n]` is `(data, n)`. It costs O(1), and it is safe whenever
  `n <= count`, which is an ordinary bounds check.
* A suffix `s[i..]` needs the address of element `i`, which takes a walk.

A reference into a sequential array is a suffix whose count is missing. That
missing count is why §4 needed an index.

A `for` loop over a sequential sequence holds exactly the missing piece. Its
cursor is the address of the current element and the number of elements
left: the suffix that starts at the current element, at no cost. In the C of
§1, these are `t13` and `s_g.len - t12`.

A pointer-pair representation would swap the two costs. A suffix from any
proven reference would be O(1), and a prefix by count would be a walk. The
count representation is the one that makes "cut a run by count" free, so this
design works with it instead of against it, and the representation stays as
it is.

### 10.2 Two relaxations of slicing

This design adds no new operations. The rule "arrays of variable-size
elements can only be sliced whole" becomes two rules. A sequential array or
slice may be sliced:

* **With any upper bound**, as in `s[..n]` and `s[..^k]`. This costs O(1)
  and is bounds-checked like any other slice.
* **With a lower bound only when that bound is the index binder of an
  enclosing `for` over the same sequence**, as in `log[i..]`. This costs O(1),
  because it reads the loop's cursor.

Combining the two, `log[i..j]` has the count `j - i`. Any other lower bound is
still an error, because it would be a walk.

With these rules, the scan from §1 becomes:

```goose
var from: Event[:] = log;
var n = 0;
for e, i in log {
    if e.t >= 100 && e.t <= 200 {
        if n == 0 { from = log[i..]; }   // the run's start, and everything after it
        n += 1;                          // the run is contiguous: each match extends it by one
    }
}
summarize(from[..n]);                    // a prefix: O(1), bounds-checked
```

This is "start with one element and extend by adjacent elements". A run is a
prefix of the suffix it started from, so extending it by one is `n += 1`, and
the element it gains is always the adjacent one, because a prefix cannot have
a gap.

The other shapes are written as follows:

* A run from the first match through the last, gaps included:
  `if n == 0 { from = log[i..]; fi = i; } n = i - fi + 1;`.
* §2's `span_before(x)` is `log[..i]`.
* §2's `span_from(x)` is `log[i..]`.

The rules:

* `i` must be the index binder of a `for` whose sequence is the receiver,
  through the same stable path (§3.3). The slice must sit in that loop's body
  itself, not in a nested function or block that could run later.
* Binders are `let`s, as the existing error `cannot assign to let i` shows. So
  checking that `i` is current needs no flow analysis: it is a check on the
  syntax.
* The result is an ordinary `SliceExpr` of the receiver. Every analysis treats
  it as it treats `a[x..y]` on fixed-size elements today. Nothing new reaches
  roots, shrinks, stores, writability, specialization keys or BCE, and
  nothing has to be proven.

### 10.3 Why not an `extend(e)` that checks adjacency

The literal reading of "extend" is a run value that grows by being passed
the next element. To check that `e` is adjacent, the run needs its end
address, which `(data, count)` does not have. That means a builder type with
three or four fields: data, count, end, and the number of elements left. The
last one keeps the run from growing past its sequence into whatever happens
to follow it in memory. Every iteration that extends the run would then pay
an address compare and carry an abort path. The builder still needs the
loop's cursor to start. Since a prefix of a suffix cannot be non-adjacent,
the check buys nothing that the count does not already give for free.

### 10.4 The two designs side by side

| | References (§2 to §4) | Cursor slices (10.2) |
|---|---|---|
| New surface | three `span_` members | none: two relaxations of slicing |
| Proof | roots for fixed-size elements; `within` data flow over reference variables for sequential elements and slices | none: the receiver is sliced directly |
| Compiler machinery | `within` on binders, variables and merges, with a scope rule; synthesized index variables and binders | one syntactic check: the bound is the current binder of a loop over the receiver; codegen reads the loop's cursor |
| The gaps of §3.1 (struct fields, records holding lists, slices) | covered only through `within` | do not arise |
| Cost | O(1), plus one hidden move per binding | O(1), with every counter the program's own |
| After storage or a call | nothing survives: a stored reference has lost its position | the captured suffix is a slice that can be stored, returned and passed |
| Who guarantees the run ends at the right element | the compiler: the run ends at `y` | the program's count. A wrong count is a wrong run, or an abort if it is too long, never memory outside the suffix |
| Order | either order | the start is captured first, which a forward scan does anyway |
| Reads like | `log.span_covering(first, last)` | a capture inside the loop, then `from[..n]` |
| Useful elsewhere | no | prefixes of any sequential data (`records[..10]`); the loop's suffix for parsers |
| Pushes into a grow-only array during the scan | the span reads the length when it is made | the suffix was cut before the pushes and does not include them (spec §3.10), so `from[..n]` past it aborts |

Neither design handles the trace recorder of §5, where a run starts at an
element found by `push` rather than by a loop.

### 10.5 Recommendation

Cursor slices are the better design.

* The machinery that the reference design needs exists only to recover a
  position the loop already has. Capturing the slice instead keeps that
  position in a value the program holds. This is §5's answer, "store the
  slice, not the references", applied inside the loop.
* The trade is the compiler-guaranteed end of the run. In return, the program
  keeps an integer, as it does for every other slice bound, and a mistake
  there ends in a bounds abort, never in unsoundness.
* Nothing in cursor slices conflicts with the reference form. If the
  reference form's ergonomics are still wanted later, it can be added on top,
  using §3.3's machinery.

The implementation is small:

* **`SliceExpr::Check`.** Allow an upper bound on sequential receivers.
  Accept a lower bound that is the index binder of an enclosing `ForLoop`
  over the same path (`SamePath`), and record that loop on the node.
* **Codegen.** For a sequential receiver, the data comes from the recorded
  loop's cursor, or from the receiver's start, and the count from the bounds.
* **Tests.** Prefixes at and past the length; `[i..]` in nested loops over
  the same and over different sequences; the rejected forms (a lower bound
  that is not a current binder, or one used inside a nested function);
  and a grow-only array pushed to during the scan.
