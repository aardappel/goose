# Slicing sequential arrays from a loop's cursor

<details>
<summary>Table of contents</summary>

- [0. Summary](#0-summary)
- [1. The gap](#1-the-gap)
- [2. Which cuts are cheap](#2-which-cuts-are-cheap)
- [3. The design](#3-the-design)
  - [3.1 Any upper bound](#31-any-upper-bound)
  - [3.2 A lower bound from a loop's cursor](#32-a-lower-bound-from-a-loops-cursor)
  - [3.3 Idioms](#33-idioms)
  - [3.4 What stays an error](#34-what-stays-an-error)
- [4. Semantics in detail](#4-semantics-in-detail)
- [5. Analyses](#5-analyses)
- [6. Is a run-time check ever needed?](#6-is-a-run-time-check-ever-needed)
- [7. Alternatives considered](#7-alternatives-considered)
  - [7.1 Spans between two references](#71-spans-between-two-references)
  - [7.2 Run-time checked spans](#72-run-time-checked-spans)
  - [7.3 An `extend(e)` that checks adjacency](#73-an-extende-that-checks-adjacency)
  - [7.4 A pointer-pair slice representation](#74-a-pointer-pair-slice-representation)
  - [7.5 Smaller alternatives](#75-smaller-alternatives)
- [8. Implementation](#8-implementation)
- [9. Open questions](#9-open-questions)

</details>

Design note, December 2026, implemented as §8 describes. The statements
about what the compiler did before were checked with small programs against
master `a4b796d3`, and the ones that decide something are quoted. The note
started as a design for spans between two element references (§7.1). Review
found that a smaller design does the same job without any proof, and that
design is the one built.

## 0. Summary

* **The gap.** A sequential array (one whose elements vary in size, spec
  §3.3) can be iterated and sliced whole, and nothing else. A scan can find
  where a run of elements starts and ends, but it cannot hand that run on as
  a slice. Sequential slices have the same gap.
* **Which cuts are cheap.** A slice is a data pointer and an element count.
  A prefix `s[..n]` is therefore always O(1), and a suffix `s[i..]` normally
  takes a walk. The one place where a suffix is free is inside a `for` loop:
  the loop's cursor already is the suffix at the current element.
* **The design is two relaxations of slicing, with no new operations.** On a
  sequential array or slice:
  * any upper bound is allowed: `s[..n]` and `s[..^k]`;
  * a lower bound is allowed when it is the index binder of an enclosing
    `for` over that same sequence: `log[i..]`, or the literal `0`.

  Both cost O(1). Every other lower bound stays an error, because it would
  be a walk.
* **The scan becomes:** capture `from = log[i..]` at the run's first
  element, count the run in `n`, and hand on `from[..n]`. Extending a run by
  its adjacent element is `n += 1`. A prefix cannot have a gap, so the
  element gained is always the adjacent one.
* **Nothing is proven, and nothing is hidden.**
  * The result is an ordinary slice expression of the receiver, so every
    analysis sees what it sees for `a[x..y]` today.
  * The only new check is syntactic: the bound must be a current loop binder.
  * The only run-time check is a slice bound, which BCE judges as it judges
    any other.
  * The count is the program's own integer. A wrong count yields a wrong run,
    or an abort if the count is too large. It never reaches memory outside
    the captured suffix.
* **No run-time provenance check exists, and none is needed** (§6).
  Storing the captured slice replaces storing references, and a check on
  variable-size elements would be a walk.
* **Rejected:** spans between two references (§7.1). That design needed a
  data-flow fact over reference variables, plus hidden index variables, to
  recover the position the loop already has. Also rejected: run-time checked
  spans (§7.2), an `extend(e)` that checks adjacency (§7.3), and a
  pointer-pair slice representation (§7.4).

## 1. The gap

A grow-only array of variable-size elements is one block: each element's
bytes directly follow the previous one's. Nothing moves, so references into
the array stay valid for as long as they can be named. A sequential slice is
a data pointer and an element count. Iteration advances a cursor by each
element's size. In the generated C, `t13` is the cursor and `t12` the index:

```c
typedef struct { uint8_t *data; int64_t len; } sl_vu32_u8;   // u8[][:]
for (int64_t t12 = 0; t12 < (s_g.len); t12++, t13 += gs_size_vu32_u8(t13)) {
    uint8_t *w_g = t13;
    ...
}
```

Slicing anything but the whole array is rejected, because a bound would
hide a walk:

```
error: arrays of variable-size elements can only be sliced whole ([..])
```

The missing shape is a scan that finds a run and hands it on. Everything
here except the marked line compiles and runs today:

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
    // the run is first..last, but no expression makes it a slice
}
```

Today's workarounds are all poor:

* Copy the run into a new array. This costs the run's bytes and an
  allocation, and the copy is no longer a view.
* Pass the whole array, plus the two references, to the consumer. Every
  consumer then reimplements "skip to the first, stop after the last", and
  sees the whole array.
* Keep a parallel index of links (reference §11). That gives random access
  to single elements, but still no view of a run.

## 2. Which cuts are cheap

Cutting a slice `(data, count)` costs one of two things:

* **A prefix**, `s[..n]`, is `(data, n)`. It costs O(1), and it is safe
  whenever `n <= count`, which is an ordinary bounds check.
* **A suffix**, `s[i..]`, is `(address of element i, count - i)`. On
  variable-size elements, finding that address is a walk of `i` elements.

A reference into a sequential array is the address half of a suffix, without
the count: nothing records how many elements follow it. Any design built on
references therefore has to recover a position from somewhere (§7.1).

A `for` loop over a sequential sequence holds both halves: the address of
the current element, and its index. Together they are the suffix at the
current element, available for free while the loop body runs. That suffix is
the thing to capture.

## 3. The design

### 3.1 Any upper bound

A sequential array or slice may be sliced with an upper bound and no lower
bound:

* `s[..n]` gives the first `n` elements;
* `s[..^k]` gives all but the last `k`.

Both cost O(1), and both are bounds-checked as any slice bound is: `0 <= n
<= s.len`. They are useful well beyond runs, for example `records[..10]`, or
"everything but the trailer". A lower bound of the literal `0` is the same
as none, so `s[0..n]` is allowed too.

### 3.2 A lower bound from a loop's cursor

A sequential array or slice `P` may be sliced `P[i..]`, or `P[i..j]`, when
`i` is the index binder of a `for` that encloses the slice and iterates `P`
itself.

* **Same sequence.** The loop's sequence and the receiver must be the same
  stable path: a `let`, a parameter, a global, or an enclosing loop's binder,
  followed by fields and no indexing. Such a path cannot be re-pointed while
  the loop runs. A loop over a `var` slice that its body may re-point
  already moves its own traversal (implementation notes, evaluation order).
  Comparing paths is `SamePath`, which already serves balanced resizes.
* **Current.** The slice must sit in that loop's body, outside nested
  functions and blocks. Binders are `let`s (`cannot assign to let i`), so
  inside the body `i` is always the current index. No flow analysis is
  needed: the rule is syntactic.
* **Value.** `P[i..]` is the current element's address and `P.len - i`
  elements. `P[i..j]` is the same address and `j - i` elements, checked as
  `i <= j <= P.len`. The length is read when the slice is made, as the loop
  itself re-reads it before each iteration.
* **Nested loops.** In `for a, i in P { for b, j in P { ... } }`, both `P[i..]`
  and `P[j..]` are allowed, and each uses its own loop's cursor.

Fixed-size elements need none of this, since every bound is already O(1)
for them.

### 3.3 Idioms

**A contiguous run**, such as the events in a time range of a sorted log.
Every match extends the run by one:

<!-- fragment -->
```goose
var from: Event[:] = log;
var n = 0;
for e, i in log {
    if e.t >= 100 && e.t <= 200 {
        if n == 0 { from = log[i..]; }   // the run's start, and everything after it
        n += 1;
    }
}
summarize(from[..n]);
```

**From the first match through the last, with gaps included.** Here the run
is the events at 120 through 180, which includes the event at 150:

<!-- fragment -->
```goose
var from: Event[:] = log;
var fi = -1;
var n = 0;
for e, i in log {
    if e.t >= 100 && e.t <= 200 && e.t % 60 == 0 {
        if fi < 0 { from = log[i..]; fi = i; }
        n = i - fi + 1;
    }
}
summarize(from[..n]);
```

**Splitting at an element.** `log[..i]` is everything before the current
element, and `log[i..]` is the current element onward. The first needs no
loop at all, only the index.

**Records that hold lists, and slice parameters.** The receiver is sliced
directly, so the shapes that defeat a proof by roots (§7.1) do not arise:

```goose
struct Para { words: u8[][] }

fn long_run(ws: u8[][:]) -> u8[][:] {
    var from = ws;
    var n = 0;
    for w, i in ws {
        if w.len >= 4 { if n == 0 { from = ws[i..]; } n += 1; }
        else if n > 0 { break; }
    }
    return from[..n];
}

fn main() {
    var doc: Para[>..] = [];
    doc.push(Para { words: ["the", "quick", "brown", "fox"] });
    doc.push(Para { words: ["jumps", "over"] });
    for p in doc { print(long_run(p.words)); }   // ["quick", "brown"], ["jumps", "over"]
}
```

**Storing a run for later.** The captured suffix and the finished run are
ordinary slices. They can be stored in a holder, returned, or passed to
another function, under the usual lifetime rules.

### 3.4 What stays an error

A lower bound on a sequential array or slice is an error unless it is the
current index binder of a loop over the receiver:

* `log[3..]`, or `log[k..]` for a computed `k`: either would be a walk
  (only the literal `0` is free).
* `log[^2..]`: a sequential array cannot find its last elements without
  walking (spec §3.3).
* `log[i..]` where `i` comes from a loop over another sequence, or from a
  `for i in 0..n` range, or where `i` has been copied into another variable.
* `log[i..]` inside a nested function or block in the loop's body.

The error message says why and shows the fix: "an array of variable-size
elements is sliced from an index other than 0 only at the index of a `for`
over it, in that loop's own body, where the loop's cursor is the element;
any other lower bound walks every element before it (§3.10)". An index of a
loop over another sequence, or over one named through a path the body could
re-point, gets a message saying so.

A `defer` in the loop's body may slice at the cursor: it runs when the
body's scope exits, while the index is still current.

## 4. Semantics in detail

* **Growth during the scan.** A loop over a `T[>..]` re-reads the length
  before each iteration, so pushes in its body extend the walk. `log[i..]`
  includes the elements present when it is made. A slice of a grow-only array
  never includes elements pushed after it was made (spec §3.10). So with
  pushes during the scan, `from[..n]` beyond what `from` saw aborts.
  Capturing the suffix later, or capturing it again, avoids this.
* **Shrinks.** A loop already keeps its sequence live for the whole body
  (reference §16, Loops), so the sequence cannot shrink while `log[i..]` is
  made. Afterwards, the captured slice blocks shrinks of `log` while it is
  live, like any slice of it (§5).
* **Writability.** The slice is as writable as the receiver, as `log[..]`
  is.
* **Empty and full.** `from[..0]` is empty, which is what a scan that found
  nothing hands on. `log[i..]` at the last element has one element.

## 5. Analyses

The result is a `SliceExpr` of the receiver, with its provenance taken from
the receiver as for `a[..]` (`SliceExpr::Check`: `LValueBase`,
`DerefLValue`, `SliceProvenance`, `SetProv`). The cursor changes how
codegen computes the data pointer, not what the slice points into. Going
through the compiler's analyses
([analysis inventory](analysis_inventory.md#3-inventory)):

* **Roots, stores, returns, branches, temporaries and holders** (spec §9.2).
  These see a slice of the receiver, exactly as they see `log[..]`.
* **Grow-only shrinks** (spec §5.1). A live `from` blocks a shrink of `log`.
  A `from` stored in a holder is recorded against `log`. A scan's references
  kept in optionals block shrinks the same way today (`cannot clear words
  while first is still used`), so a slice is no worse than the references it
  replaces.
* **Grow-shrink arrays, limited arrays and pools** have fixed-size elements,
  and so are not affected.
* **Writability, relative references and threads.** These treat the result
  as any slice of the receiver.
* **Specialization keys and recursion.** Nothing is added. The rule is local
  to one body.
* **BCE.** A prefix bound is judged as every slice bound is (`JudgeSlice`).
  `log[i..]` needs no check, because the loop's own condition gives
  `i < log.len`. `from[..n]` keeps its check unless BCE can relate `n` to
  `from.len`. In a `checkfree` function, an `assert` before the cut states
  the fact, as the reference recommends for kernels.
* **Optimizer and codegen.** The slice names the loop it reads, so inlining
  copies them together. The cursor is a C local of the loop (`t13` above),
  in scope throughout its body, including in nested loops.

## 6. Is a run-time check ever needed?

A run-time check of provenance would only be needed where the compiler could
not tell which array, or which part of an array, a position belongs to. With
cursor slices, positions never leave the loop: what leaves is a slice, and a
slice carries its own extent. The cases that the reference design had to
reject or check (§7.1) become stored slices:

* **Scan, then cut, in one body.** This is the shape of §3.3.
* **Scan in a helper, cut in the caller.** The helper returns `from[..n]`,
  or `from` together with `n`.
* **A range completed or edited later.** Store the captured suffix and the
  count. Extending the range is a larger count, and shrinking it is a
  smaller one.

For variable-size elements, a run-time check of a stored *reference* could
not avoid a walk anyway:

* a `T[]` or a sequential slice stores no byte extent;
* a `T[>..]` could test an address range in O(1), but the count would still
  take a walk.

For fixed-size elements, indices and ordinary slicing already serve.

One shape remains unserved: a run that starts at an element added by `push`
rather than found by a loop. An example is a trace recorder whose regions
open in one call and close in a later one. A suffix captured at the push
would not include the later pushes (§4), and a position kept as an integer
cannot be turned back into an address without walking. If this shape turns
out to be common, the fix is a way to capture a position at `push` that
survives later growth, not a run-time check (§9).

## 7. Alternatives considered

### 7.1 Spans between two references

The first design was three builtin members on every array kind and slice:

* `a.span_covering(x, y)`: `x` through `y`, inclusive, in either order;
* `a.span_from(x)`;
* `a.span_before(x)`.

Each was proven at compile time and O(1), or else an error. It failed on
two counts.

**Proving the references are in the receiver.** For fixed-size elements,
`index_of`'s proof (`RootedAtReceiver`) covers some cases: an exact root at
the receiver, in storage that holds the element type only as that array's
elements. Probes with `index_of` gave:

| Shape | Proven by roots | Probe |
|---|---|---|
| A scan of a local array into optionals | yes | `1..4` |
| A callee given the array by reference and the references | yes, per caller | `3`. With another array's references: `this one is rooted at a` |
| A local holder whose stores all came from the array | yes | `1` |
| References loaded from `in pool` links | yes | `2` |
| A holder of references into two arrays | no | `may point into xs or ys` |
| A call that may return an element of either of two arrays | no | `root is not known exactly` |
| A struct with another field of the element type (`struct Doc { id: i64, xs: i64[>..] }`) | no | `rooted at d, which may hold i64 values outside that array` |
| An array inside an element of another array (records holding lists) | no | `rooted at ps, which may hold i64 values outside that array` |
| Any slice receiver | no | a reference from `biggest(xs[2..5])` is rooted at `xs`: a root names the array, not the part |

The last three are where sequential arrays and their consumers usually live.
Covering them took a new fact, `within`: the reference was drawn by a `for`
over a stable path, and kept only in local reference variables. Tracking it
meant following bindings and merges, a scope rule for loop binders in the
path, and soundness that depended on never keeping the fact wrongly.

**The count.** A sequential span still needs its element count, and a
reference has no position. To avoid a walk, every reference variable that
`within` covers had to carry a hidden index: the loop's counter, copied at
each binding through synthesized variables and binders. In the end this
machinery recovered the position that the loop already had, and that a
cursor slice keeps in a value the program holds.

What the reference design offered in return:

* the compiler guaranteed that a run ended exactly at `y`;
* it read naturally, as `log.span_covering(first, last)`;
* it did not care about order.

It could still be added later as sugar over cursor slices, if those strengths
turn out to matter.

### 7.2 Run-time checked spans

A twin form such as `span_checked`, or `range_index`'s single form with an
implicit check, would check that the references are elements of the
receiver. For a sequential receiver that check is a walk from the start,
since only a `T[>..]` knows where its bytes end, and even there the count is
a walk. That means walking the array again to prove what the scan just found,
and one name with an implicit check would also hide the cost. A case that
truly needs the check did not turn up (§6). The address-range argument behind
such a check still holds, and is recorded here for a future checked
`index_of` on fixed-size elements:

* a `T&` points only at a `T`;
* no `T` contains a `T` (spec §3.4);
* zero-size types are never elements.

Together these mean the only `T`s in an array of `T`'s element region are
its elements.

### 7.3 An `extend(e)` that checks adjacency

A run value could grow by being handed each next element. Checking that `e`
is adjacent needs the run's end address, which `(data, count)` lacks. That
means a builder type of three or four fields: data, count, end, and the
elements left, so that the run cannot grow into whatever follows its sequence
in memory. Every extension would also pay a compare and carry an abort path
in the loop. A prefix of a suffix cannot be non-adjacent, so the check buys
nothing that the count does not.

### 7.4 A pointer-pair slice representation

Storing sequential slices as `(data, end)` swaps which cut is cheap. A suffix
from any reference becomes O(1), and a prefix by count becomes a walk.
`.len` becomes a walk too. So does whole-slicing a `T[]`, which happens at
every call that takes a `T[:]`, because the array's end must be found. The
count representation gives O(1) length and O(1) prefixes, and this design is
built on exactly those.

### 7.5 Smaller alternatives

* **References as slice bounds, `a[x..y]`.** References are transparent, so
  for integer elements `xs[r1..r2]` already means indices read through the
  references.
* **The element binder instead of the index binder,** as `log.span_from(e)`
  where `e` is the loop's element binder. This is equivalent, and needs no
  index in scans that only count. It is a new name, though. `log[i..]`
  reads as the slicing it is, and the scans that need gaps use indices
  anyway.
* **Suffix cursors for `while` loops,** with an O(1) `s.first` and `s.rest`
  on sequential slices. A hand-written scan then holds its suffix directly,
  and cuts runs with `[..n]` as above. This complements the design rather
  than replacing it (§9).

## 8. Implementation

* **The checker** (`SliceExpr::Check`, `TypeCheck::CheckCursorBound`). A
  sequential receiver takes any upper bound. A lower bound must be the
  literal `0`, or an identifier whose variable is the index binder of a
  `ForLoop` over an array or slice in the current frame's scopes, whose
  sequence is `SamePath` with the receiver. A nested function or function
  value is a frame of its own, so the search does not reach a loop outside
  it. Nothing is recorded on the node.
* **BCE** needed nothing. The loop's own facts already give `0 <= i <
  log.len`, so `log[i..]` loses its check, and `from[..n]` keeps its own
  unless an `assert` relates `n` to `from.len`.
* **Codegen.** `ForLoop::CgStmt` records each sequential loop's cursor by
  its index binder (`CodeGen::cursors`). `GenSlice` takes a sequential
  slice's data from the receiver, or from the cursor of the index binder
  that is its lower bound, and its count is `hi - lo` after the ordinary
  check. Inlining copies the loop and the slice together, and the index in
  the copy is the copied loop's binder, so the lookup finds the copy's
  cursor. A lower bound that is not a recorded binder is an internal error.
* **Documentation.** Reference §5 (element restrictions), §7 (a new
  "Slicing a sequential array") and the glossary; spec §3.3 and §3.10; the
  implementation notes on `for`.
* **Tests.** `codegen/sequential_cursor_slices.goose` covers the idioms,
  prefixes, `[..^k]`, `[0..n]`, `[i..]` and `[i..j]` on arrays, slices,
  references, globals and fields of loop binders, nested loops over the
  same and different sequences, a `defer`, pushes during a scan and a
  `checkfree` function with an `assert`, with BCE annotations.
  `runtime/sequential_slice_past_capture.goose` aborts on a count past the
  captured suffix. The `errors_tc/seq_slice_*` fixtures reject each form of
  §3.4 and a `clear` while a captured suffix is live, and
  `errors_tc/checkfree_cursor_slice_count.goose` a `checkfree` function
  without the `assert`.

## 9. Open questions

* **Positions at `push`.** Should `push` be able to yield the suffix at the
  new element, so that §6's trace recorder can store it? Such a suffix would
  need to stay extendable as the array grows. That rules out an ordinary
  slice (spec §3.10), and probably needs a position type of its own.
* **`s.first` and `s.rest`.** Should sequential slices get O(1) `first` and
  `rest`, for hand-written scans and parsers?
* **Trailing blocks.** A trailing block in the loop body runs during its
  call, so the cursor is still current there. Should the rule admit `[i..]`
  inside one?
* **BCE.** Should BCE learn `log[i..].len == log.len - i`, and a counter
  that is incremented once per iteration, so that `from[..n]` loses its
  check in the common scan?
