# Slicing sequential arrays

A sequential array is one whose elements vary in size, such as `u8[][>..]`
or an array of structs with a `u8[varint]` field. This note is about cutting
runs out of such an array: what the language allows today, and the four
places where it could allow more.

## What Goose has today

The elements of a sequential array lie directly after one another. A slice
of it is a data pointer and an element count, like any slice. That makes the
two ways to cut one very different in cost:

* a **prefix** `s[..n]` is the same pointer and a smaller count;
* a **suffix** `s[i..]` needs the address of element `i`, and finding that
  takes a walk over the `i` elements before it.

The one place where a suffix is free is a `for` over the sequence, whose
cursor is the address of the current element. So a sequential array or slice
takes any upper bound (`s[..n]`, `s[..^k]`), and as a lower bound only the
literal `0` or the index of a `for` over that same sequence, in that loop's
own body. The rule is [spec §3.10](../goose_spec.md#310-slices), and the
[reference](../reference.md#slicing-a-sequential-array) shows the idiom it is
for: a scan captures `from = log[i..]` at a run's first element, counts the
run in `n`, and hands on `from[..n]`.

Any other lower bound is an error on purpose, because it would hide a walk:
`log[3..]`, `log[k..]` for a computed `k`, `log[^2..]`, a copy of a loop's
index, and the index of a loop over another sequence or over one that the
body could re-point. A program that needs random access to the elements keeps
an array of links to them, `(Event&<u32 in log>)[>..]`, whose elements are
fixed-size. A slice of that array is a run too, at four bytes an element,
but it is a slice of links and not an `Event[:]`.

Nothing about a run is proven: the count is the program's own integer. A
wrong count gives a wrong run, or an abort if it is past the end of the
captured suffix, and never reaches memory outside it. The extensions below
should keep that property, and keep every O(n) step visible in the source.

## Open work

### A suffix for hand-written scans

A `for` is the only construct that can step through a sequential array. That
leaves out scans that a `for` does not express:

* a parser that decides in the body how many elements to consume;
* a merge of two sorted logs, which advances one of two cursors at a time;
* a coroutine that yields while it walks. A `yield` in a `for` over elements
  that are not fixed-size is an error, since the loop's cursor cannot be kept
  across a suspension ([coroutines.md](coroutines.md), the limits on what may
  be live at a yield).

The suggestion is two O(1) members of a sequential slice: `s.first`, a
reference to its first element, and `s.rest`, the slice without it. Neither
exists today.

```goose
var a = log1[..];
var b = log2[..];
while a.len > 0 && b.len > 0 {
    if a.first.t <= b.first.t { emit(a.first); a = a.rest; }    // proposed
    else                      { emit(b.first); b = b.rest; }
}
```

`s.rest` costs one step of the walk a `for` makes, and both abort on an empty
slice. The suffix is then a slice that the program holds, which can be cut
with `[..n]`, stored, and kept in a coroutine's frame as any slice can. It
needs no new rule in the checker: both are rooted where `s` is. The bounds
check of each would be elided where `s.len > 0` is known, as an index of `0`
is.

What has to be decided is the names, since `first` and `rest` would be
members of slices only, and whether slices of fixed-size elements get them as
well, where `s[0]` and `s[1..]` already say the same.

### `[i..]` in a trailing block

A trailing block in a loop's body is a function value, so a slice at the
cursor is an error inside it:

```goose
for e, i in log {
    with_lock(m) { from = log[i..]; }     // error today
}
```

A function value cannot be stored or returned (spec
[§7.6](../goose_spec.md#76-static-function-values)), so it only ever runs
during a call made from the body, while the index is still current. Allowing
it would be sound. The checker's search for the loop (`CheckCursorBound`)
would look through the frames of function values, and still stop at a nested
function's. Codegen finds the cursor by the loop's index binder
(`CodeGen::cursors`), as a local of the C function the loop is in. A block is
spliced into the function that calls it, which is that same C function only
if the callee was inlined. Otherwise the cursor has to be handed over as a
captured variable is, which is the actual work.

No program in the repository has wanted this. The way around it is to make
the slice in the loop's body and use it in the block.

### The bounds check on `from[..n]`

`log[i..]` needs no check, because the loop gives `i < log.len`. The cut
`from[..n]` at the end of a scan keeps its check, and in a `checkfree`
function it needs an `assert(n >= 0 && n <= from.len)` before it. It is one
check per run found, so the gain is in not having to write the `assert`, and
not in speed.

The bounds-check pass already knows that a counter stepped at most once per
iteration is at most the number of iterations
([implementation §5.7](../implementation.md#57-loops-and-invariants)), so
`log[..n]` after such a loop has no check. Two facts are missing for `from`:

* `from.len == log.len - i` at the capture. A fact of the pass relates two
  variables or lengths and a constant, and this one relates three.
* The counter starts at zero where `from` is captured, and gains at most one
  per iteration from there. So `n` is at most what the loop has walked since
  the capture, which is at most `from.len`.

Neither fits the pass's domain by itself. It would take a special case for a
slice captured at the cursor together with the counter reset beside it, and
that should wait until a kernel turns up whose `assert` is a nuisance.

### A position taken at `push`

One shape is not served: a run that starts at an element which the program
adds, instead of one that a loop finds. An example is a trace recorder whose
regions open in one call and close in a later one. When a region closes,
the program knows how many elements it holds, but it has no slice that
starts at its first element.

A suffix taken at the `push` would not do. A slice of a grow-only array never
includes elements pushed after it was made, so its length would be one for
good. An index does not help either, since turning it back into an address is
the walk. What would serve is a position type of its own: the address of an
element in a `T[>..]`, together with its index, that is cut into a slice with
the array's length at that time. Elements of a grow-only array never move, so
the address stays good for as long as the array does not shrink, and the
shrink rules would have to treat a position as they treat a reference into
the array.

That is a new type for one shape, and the shape has not come up in a program
yet. Until it does, the array of links above is the answer. It costs four
bytes for each element of the log, and the consumer takes links.

## What was considered and not chosen

* **Spans between two element references** (`log.span_covering(first, last)`)
  were the first design. A reference carries no index, so the compiler had to
  carry a hidden one beside every reference variable a loop bound, and needed
  a new data-flow fact to prove that both references came from this array.
  Root information alone could not prove it for a slice receiver, for an array
  inside an element of another array, or for a struct with another field of
  the element's type, which is where sequential arrays usually are. All of
  that recovered a position that the loop already has. The form does say
  directly that a run ends at `last`, and it could still be added as sugar
  over cursor slices.
* **Spans checked at run time.** For a sequential array the check is a walk
  from the start, to prove what the scan just found.
* **Extending a run by handing it the next element** (`run.extend(e)`). To
  check that `e` is adjacent, the run has to store its end and what is left
  of its sequence, and every step pays a compare. A prefix of a captured
  suffix cannot have a gap, so there is nothing to check.
* **Slices as a pair of pointers.** A suffix from any reference would then be
  O(1), but `.len`, a prefix by count and slicing a whole `T[]` would each
  become a walk, and the last of these happens at every call that takes a
  `T[:]`.
* **The loop's element binder as the bound**, as in `log.span_from(e)`. It is
  the same operation under a new name, and the scans that need gaps use the
  index anyway.
