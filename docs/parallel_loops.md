# Parallel loops: `simd for` and `par for`

When the iterations of a `for` loop do not depend on one another, you can
put a qualifier in front of it to run them in parallel: `simd` uses the
lanes of the CPU's vector registers (running four, eight, or sixteen
iterations at a time on one thread), and `par` distributes iterations across
the program's thread pool. The compiler verifies independence before
parallelizing the loop. The rules for
[reductions](#results-that-are-not-per-element) and
[exactness](#exactness) describe when results can differ from a plain loop.

The body of a `simd for` is ordinary Goose code with `if`, `while`,
`break`, structs, and function calls. The compiler vectorizes it
automatically without special vector types, intrinsics, or annotations
marking which values vary across iterations. This document explains what a
parallel loop body may do, how the compiler lowers it, what affects
performance, and what to expect across CPUs and C compilers, followed by
examples.

[Reference §22](reference.md#parallel-loops-par-for-and-simd-for) gives a
short summary, [spec §11.3](goose_spec.md#113-parallel-loops-simd-for-par-for-par-simd-for)
gives the exact compiler rules, and
[design/child_threads.md](design/child_threads.md) covers what is still
open.

**Contents**

1. [The model](#1-the-model)
2. [What a body may do](#2-what-a-body-may-do)
3. [`simd for`: how the body runs](#3-simd-for-how-the-body-runs)
4. [What is fast](#4-what-is-fast)
5. [Hardware and C compilers](#5-hardware-and-c-compilers)
6. [`par for`: threads](#6-par-for-threads)
7. [Examples](#7-examples)
8. [A checklist](#8-a-checklist)
9. [What is not there yet](#9-what-is-not-there-yet)
10. [What it costs to build](#10-what-it-costs-to-build)

---

## 1. The model

```goose
import std;

fn brighten(px: f32[:], gain: f32) {
    simd for &p in px { p = min(p * gain, 1.0); }
}

fn main() {
    var px: f32[>..] = [0.125, 0.5, 0.75, 0.875];
    brighten(px, 1.5);
    print(px);
}
```
```
[0.1875, 0.75, 1.0, 1.0]
```

Without `simd`, this is an ordinary loop over the pixels. With `simd`, the
compiler checks that no iteration reads what another writes and compiles
the body to process a full vector register of pixels at a time: four under
SSE2, eight under AVX2, and sixteen under AVX-512. Even though `min` is a
standard library function containing an `if`, it compiles to a per-register
compare and select with no branch.

The qualifiers go in front of any form of `for`:

| Loop | Where the iterations run |
|---|---|
| `simd for` | on the calling thread, a register of iterations at a time |
| `par for` | on the program's thread pool, in contiguous runs, one per thread; the calling thread takes one too |
| `par simd for` | both: runs on threads, lanes within each run |

Three rules apply to all three forms:

**Each iteration computes the same result as the plain loop.** The usual
arithmetic and bounds checks still apply. If several iterations fail,
any one of them may report the error. A reduction can group operations
differently, which can change float rounding or trigger a debug integer
overflow at a different partial sum.

**The qualifiers allow parallel execution rather than requiring it.** When
lanes or threads are unavailable, the loop runs sequentially: `goose run`
uses an in-process C compiler with neither, debug builds do not lower SIMD
lanes, and `GOOSE_THREADS=1` disables worker threads.

**Independence is checked at compile time.** "Independent" has a precise
definition ([section 2](#2-what-a-body-may-do)), and violating it produces
a compile error naming the offending line. A marked loop cannot introduce
undefined behavior, data races, or conflicting lane writes at run time.

Choosing a qualifier depends on how much work the loop does:

* `simd` has no startup overhead, so it works for loops of any size: a
  thousand pixels, a single row, or a small array of particles.
* `par` dispatches work to other threads, which takes microseconds, so it
  only pays off when the loop has at least about a millisecond of work: a
  full frame, a million rows, or a simulation step. On smaller loops it is
  slower than a plain loop ([section 6](#6-par-for-threads)).
* Large computations usually nest both: a `par for` over rows or blocks,
  with a `simd for` over the elements inside each
  ([Mandelbrot](#71-a-loop-inside-the-body-mandelbrot) below).

---

## 2. What a body may do

An iteration may read any accessible value, but may only write to data it
owns. The rest of this section defines what an iteration owns.

### Reads

Everything the body captures, the enclosing function's variables and the
globals, is read-only inside it, and in the functions it calls. Locals
declared in the body belong to the iteration and are written freely.

### Writes

With `i` the loop's index, an iteration owns:

* the element a `for &x in xs` binds;
* the element `a[i]` of a captured array, at exactly the iteration's index;
* a chunk of a captured array, `a.chunk(i, n)` or `a.chunk_at(bounds, i)`:
  the `i`-th of `n` contiguous runs, or the run between two entries of a
  bounds array ([section 6](#6-par-for-threads));
* anything inside those: a field of the element, an element of the chunk.

`a[i + 1]` and `a[j]` are not owned by the iteration, even when you know
no two iterations would collide, and neither is a slice created inside the
body. The compiler does not try to prove index disjointness; ownership is
checked purely by syntactic form so the rule stays predictable. The loop
index is read-only in the body (including through a reference), since it
identifies the owned element. A reference or slice stored inside an owned
element could point anywhere, so any write through it (such as `=` or
`++`) is also rejected.

```goose
import std;

fn shift(a: f32[:]) {
    simd for i in a.len - 1 { a[i + 1] = a[i]; }    // error: a[i + 1] is the next iteration's
}

fn main() {
    var a: f32[>..] = [1.0, 2.0, 3.0];
    shift(a);
}
```

This loop is not independent because each iteration reads what the previous
one wrote. It must stay a plain `for` or be restructured
([a running sum](#710-a-loop-that-is-not-independent-a-running-sum)
below).

### Two arrays

An array written by the loop can only be read at the iteration's own index,
both directly in the body and in any helper function it calls (reads of
captured arrays or globals inside a helper count as reads at the call
site). Any other array can be read at arbitrary indices such as
`src[i - 1]` or `table[k]`, as long as it is a different array. Two local
arrays are known to be distinct, as are two parameters with different
element types like `u8[:]` and `i64[:]`. Two parameters with the same
element type might be the same array or overlapping slices, so if a
function writes one in a marked loop and reads the other, one of them must
be marked `distinct`:

```goose
import std;

// dst is written at i and src is read around i, so they must not be the
// same array: `distinct` says so, and every call is checked for it.
fn blur(dst: distinct f32[:], src: f32[:]) {
    assert(dst.len == src.len);
    simd for i in 1..src.len - 1 {
        dst[i] = 0.25 * src[i - 1] + 0.5 * src[i] + 0.25 * src[i + 1];
    }
}

fn main() {
    var src: f32[>..] = [0.0, 0.0, 4.0, 0.0, 0.0, 8.0, 8.0, 8.0];
    var dst = copy(src);
    blur(dst, src);
    print(dst);
}
```
```
[0.0, 1.0, 2.0, 1.0, 2.0, 6.0, 8.0, 8.0]
```

`distinct` enforces that the arguments do not alias for the duration of the
call. Both `blur(a, a)` and `blur(a[1..], a)` are rejected at the call
site. If another argument is an array of tables, storing `out` into
`tables[0].values` would let the loop read through that field while writing
`out`. The compiler rejects that store even outside the loop, inside a
helper or callback, or if the field is later restored. Setting the field on
a local copy of the table is fine.

Two parameters are known not to alias by type only when neither element
type can contain the other. If `Particle` has an `f32[3]` field, an
`f32[:]` parameter could be a slice of one particle's field inside a
`Particle[:]` parameter, so that pair needs `distinct` just like two
`f32[:]` parameters. A global read in the body is checked the same way as a
parameter: if the written parameter could view the global's storage, they
may alias, unless the global is marked `const`. Finally, `bytes_of` returns
a `u8[:]` view over any array type; the compiler tracks which `u8[:]`
slices may come from `bytes_of` and treats them as potentially aliasing any
array.

### Functions the body calls

Functions called from the loop body follow the same rules:

* An iteration may pass data it owns to be modified (`update(ps[i])`,
  `fill(out.chunk(i, n))`). Captured values are passed read-only.
* Any read inside the function counts as an arbitrary-index read at the
  call site. This includes captured variables, globals, and data reached
  through references stored in arguments or globals. Calling a helper that
  sums an array being written by the loop is an error at the call site.
* The function may not write through a reference or slice stored inside an
  argument, even if the iteration owns the argument: owning an element does
  not give ownership of the backing array behind a `buf: u8[:]` field.
  Mark such a field `const` if the function only reads it, so the function
  can still write the element's other fields.
* A returned reference or slice is writable only if it points inside a
  writable argument: `first(out.chunk(i, n))` is writable, whereas a slice
  taken from a global or loaded from a field is not.
* For a `recursive` function, the compiler combines the effects of every
  function in its recursion cycle and assumes it may write through any
  references passed to it.

A nested function or a block argument may access variables from the
enclosing function, and those accesses are checked directly: writing to one
is an error at the call site. Because `distinct` only compares parameters
of the same call, a parameter of the function containing the loop can still
alias an outer variable; pass that variable as a parameter too if you need
`distinct`.

Each field of a `root struct` has its own storage: a loop may write
`w.pos[i]` while reading all of `w.vel` and `w.dt`.

### A loop inside another

A marked loop may be nested inside another, most commonly a `simd for` over
a row inside a `par for` over the rows. Each loop is checked against its
own index, and the inner loop's reads and writes also count toward the
outer loop's body:

* The inner loop may only write into storage owned by the outer iteration:
  a chunk taken by the outer iteration, the outer loop's `for &row`
  element, an element at the outer index (`grid[j][i]`), or a local array
  declared in the outer body. Writing `out[i]` in the inner loop when `out`
  is captured by both loops is an error, because every outer iteration
  would write the same elements.
* Reads of a captured array in the inner loop count as reads in the outer
  loop. If the outer loop writes to that array, the inner loop can only
  read from the outer iteration's owned portion.
* A reduction in the inner loop on a variable declared outside both loops
  also acts as a reduction for the outer loop.

```goose
import std;

fn ramp(out: i32[:], w: i64, h: i64) {
    assert(out.len == w * h);
    par for j in h {
        let row = out.chunk(j, h);          // this row is iteration j's
        simd for i in w { row[i] = (j * 10 + i) as! i32; }
    }
}

fn main() {
    var out: i32[>..] = [];
    out.resize(12, 0);
    ramp(out, 4, 3);
    print(out);
}
```
```
[0, 1, 2, 3, 10, 11, 12, 13, 20, 21, 22, 23]
```

### Results that are not per-element

A loop that adds up, counts, or finds a smallest value writes one variable
from every iteration. That is allowed in the forms the compiler can
combine afterwards, called reductions:

* An integer `var` of the enclosing function that the body only updates
  with `+=`, `-=`, `*=`, `&=`, `|=`, `^=`, `++` or `--`. The result is
  exact under wrapping arithmetic. In a debug build a partial result may
  overflow in one order and stay in range in another.
* A float declared `reduce var` and updated with `+=`, `-=` or `*=`.
  Because floating-point addition depends on evaluation order, `reduce`
  explicitly opts in to a non-sequential accumulation order. That order is
  fixed across machines, thread counts, and all three loop qualifiers, so
  the result is reproducible. Even with one iteration per block, multiple
  updates within a single iteration are combined before being folded into
  the initial value.
* Either type updated as `x = min(x, e)` or `x = max(x, e)`, with the
  variable first and using `std`'s `min` and `max`, since minimum and
  maximum do not depend on order.

A `reduce var` uses this fixed order: the range is split into at most 256
blocks, each block accumulates across 16 lanes, and then the lanes and
blocks are folded in order. The body cannot read a reduction variable,
since its value is only finalized after the loop.
[Sums, extremes and counts](#78-sums-extremes-and-counts) below shows an
example. If a float sum must match sequential order, write per-iteration or
per-chunk partial sums to an array and sum them afterward.

### What a body may not do

* **Leave the loop.** No `return` or `break` out of the marked loop
  (`continue` still ends the current iteration, and inner loops can `break`
  and `continue` normally). A search for the first match cannot be a marked
  loop; write per-element results and scan them afterward, or reduce with
  `min` over the matching indices.
* **Perform side effects.** No `print`, queue operations, starting or
  waiting for workers, `exit`, or `extern fn` calls not declared `pure`. A
  `par` loop also forbids calling externs from a `main_thread_only`
  package, even through a helper. `assert` and runtime abort checks are
  allowed and terminate the program as usual.
* **Format composite types.** `format` into a local `u8[..n]` supports
  numbers and strings, but formatting a struct, another array type, or a
  type with a `format` overload requires a builder on a data stack, which a
  parallel loop body does not have; format the fields individually instead.
* **Grow allocations.** Captured arrays are read-only, and locals in the
  body must have fixed size (numbers, structs, fixed arrays). Because the C
  backend places fixed values larger than 4096 bytes on a data stack, keep
  large scratch arrays outside `par` loops and loops with float reductions,
  and give each iteration its own chunk. An iteration that produces a
  variable number of results can write them into its own chunk of a
  preallocated array and record the count (see
  [a histogram by partition](#79-a-histogram-by-partition) for a similar
  pattern).
* **Call non-inlinable functions (in `simd for`).** Every Goose function
  called from a `simd for` body is inlined regardless of size so the body
  can be vectorized as a single block. `recursive` functions, `simd fn`s,
  and calls dispatched over enum variants cannot be inlined and are
  rejected in `simd for`. A `par for` body may call all three.

### The messages, and what to do about them

| The compiler says | It means | Usually you want |
|---|---|---|
| `this path writes into a, which the enclosing function owns` | a write to a captured array at something other than the iteration's own index: `a[i + 1]`, `out[j * w + i]`, `bins[x >> 6]` | to bind the element with `for &x`, or take the iteration's chunk (`out.chunk(j, h)` is row `j` of an image); for writes that really collide, such as a histogram's, a chunk of private counters per iteration |
| `src may alias parameter dst, which the iterations of this simd for write`, or `dst and src are both owned at the iteration's index ..., but may view the same storage` | one parameter is written and another is read, and the two might be one array: they have the same element type, or one's elements hold the other's, or one may be a `bytes_of` view | `distinct` on one of the two |
| `out is written at the index of this simd for, which is inside a par for` | the inner loop writes an array that both loops capture, so every iteration of the outer loop would write the same elements | the outer iteration's own part of the array, taken ahead of the inner loop: `let row = out.chunk(j, h);` |
| `TABLE may alias parameter dst ...: a parameter may view a global's storage whatever is distinct` | a global is read and a parameter written, and the parameter might be a view of the global. `distinct` tells parameters apart from one another only, and a `let` global is no safer than a `var`: `let` fixes what the name stands for, not the contents | `const` on the global if nothing writes it; otherwise the global passed as a parameter, or what the loop needs of it copied into a local before the loop |
| `a may alias parameter out ...: a parameter may view a variable of the function around this one, or of the caller of a block, whatever is distinct` | a nested function or a block reads a variable of the function around it while a parameter that could be that variable's array is written | the variable passed as a parameter, `distinct` on one of the two |
| `poke writes through a reference or slice held in what its parameter h is handed, into a` | a function writes through a slice or reference stored in its argument; the iteration owns the argument, not what it points to | the storage itself handed to the function as the iteration's chunk or element; `const` on the field if the function only reads through it |
| `peek reads through a reference or slice loaded out of storage, into a, which the iterations ... write` | a function reads an array the iterations write, through a reference in its argument or in a global | what the function needs taken before the loop, or the iteration's own part handed to it |
| `parameter out of f is distinct, but this call may hand it storage that v holds a reference or slice into` | the call passes an array as a `distinct` parameter and, as another argument, something that holds a view of the same array | two arrays, or a function that takes the view apart itself |
| `r is storage the iterations ... write`, at `r.len` | the length is read through a reference, of an array with a length of its own (`T[..k]`) that an iteration pushes to, or of a slice an iteration assigns | the length taken before the loop, or read at the iteration's own index |
| `a is chunked as chunk(n()) in two places ..., and the count or the bounds are a call's result` | one array is chunked in two places using a function call for the count, which could return different values | `let n = ...;` before the loop, and `a.chunk(i, n)` in both places |
| `format renders a P in a builder of its own, which needs a data stack` | `format` of a struct, or of a value with a format overload, in the body or in a function it calls | the fields formatted one by one, or the text made after the loop |
| `the count of a chunk must be the same in every iteration` | the count or bounds of a chunk depend on the index or on a variable of the body, directly or through a function or block that reads one | a count computed before the loop |
| `cannot write through this reference: non-writable provenance`, at a use of the loop's index | the body writes the index through a reference | a copy: `var k = i;` |
| `sum is a float variable of the enclosing function, which the iterations ... may accumulate only if it is declared reduce var` | a float sum in a marked loop | `reduce var sum = 0.0;` if a fixed non-sequential accumulation order is acceptable |
| `total is a variable of the enclosing function: the iterations ... may not assign it` | a captured variable assigned outright | a per-iteration element, or a reduction |
| `return cannot leave the body`, `break cannot leave the body` | an early exit from the marked loop | a per-element result, or a plain loop |
| `cannot .push through a non-writable value` | an iteration growing a captured array | a preallocated output, written by chunk |
| `extern fn clock_ns is not declared pure` | a C function with effects, or one not yet declared `pure` | `extern pure fn` if the function is pure |
| `depth is recursive, which no inliner removes` | a call in a `simd for` body that cannot be inlined | a `par for`, or the recursion turned into a loop |

---

## 3. `simd for`: how the body runs

The compiler rewrites the body to run `W` consecutive iterations at once,
each in a *lane* of a vector register. `W` is the register's width divided
by the width of the numbers in the loop: 8 for `f32` under AVX2.

The compiler classifies every value in the body into one of two kinds. A
value that is identical across all iterations, such as `gain` in the first
example or anything computed solely from captured values, stays a scalar. A
value that varies across iterations becomes a vector with one lane per
iteration. The loop index is a special case: lane `k` holds the base index
plus `k`, so `a[i]` and `a[i + 1]` access contiguous elements that are
loaded and stored as full vectors.

Control flow driven by a varying value cannot use a regular branch because
different lanes may take different paths. Instead, it becomes a *mask*
tracking which lanes are active for the current statement:

```goose
import std;

// A tone curve with a different rule per range, and a cube root by Newton's
// method, which takes a different number of steps for each element.
fn shape(xs: f32[:], roots: distinct f32[:], steps: i32[:]) {
    assert(roots.len == xs.len && steps.len == xs.len);
    simd for &x, i in xs {
        var g = x;
        var n: i32 = 0;
        while n < 40 {
            let g2 = (2.0 * g + x / (g * g)) / 3.0;
            if abs(g2 - g) <= 0.000001 * g { break; }
            g = g2;
            n += 1;
        }
        roots[i] = g;
        steps[i] = n;
        if x < 1.0 {
            x = x * x;                           // darken the low end
        } else if x < 8.0 {
            x = 1.0 + (x - 1.0) * 0.5;           // compress the middle
        } else {
            x = 4.5;                             // clip
        }
    }
}

fn main() {
    var xs: f32[>..] = [0.5, 1.0, 3.0, 8.0, 27.0, 1000.0];
    var roots: f32[>..] = [];
    var steps: i32[>..] = [];
    roots.resize(xs.len, 0.0);
    steps.resize(xs.len, 0);
    shape(xs, roots, steps);
    print(xs);
    print(roots);
    print(steps);
}
```
```
[0.25, 1.0, 2.0, 4.5, 4.5, 4.5]
[0.7937005, 1.0, 1.4422497, 2.0, 3.0, 10.0]
[5, 0, 5, 7, 9, 15]
```

What happens to each construct:

* **`if` / `else`.** Short branches are evaluated for every lane and
  combined with a per-lane select and no branch instruction, as in the
  three-way `if` at the end of the body above. Longer branches run under a
  mask and are skipped entirely when no lane is active. Masked stores write
  only the active lanes.
* **`while` and `loop`.** The loop continues until all lanes exit. Once a
  lane's condition becomes false, that lane becomes inactive and keeps its
  values while the remaining lanes continue. In the Newton loop above, a
  vector containing `1000.0` iterates until that lane finishes, while lanes
  that converged in five steps remain masked off.
* **`break`, `continue`, and `return` in an inlined function** clear those
  lanes from the active mask until the enclosing construct finishes.
* **`&&` and `||`** evaluate both sides when the right-hand side has no
  trapping operations, and otherwise evaluate the right-hand side under the
  left-hand side's mask.
* **Checks.** Any bounds check the compiler cannot eliminate becomes a
  masked vector compare and a single branch to the abort path. Inactive
  lanes never fault: out-of-bounds lookups or divisions in untaken branches
  do not execute for masked-off lanes.

Any trailing iterations that do not fill a full register (at most `W - 1`)
run in a scalar tail loop. The entire loop also runs scalar when SIMD
lowering is unavailable.

### What the lanes can hold

| In the body | In lanes |
|---|---|
| numbers of every type and `bool` | one vector |
| a struct of those, nested or not (`float3`, a `Particle`) | a vector per field; `p.pos + p.vel * dt` is three multiplies and three adds, each for all lanes |
| a fixed array declared in the body | an array of vectors |
| `a[i]`, `a[i + n]`, the `&x` of the loop | consecutive elements: one load, one store |
| an element that is a struct: `ps[i].vel.x`, the `&p` of the loop | each field the body touches is loaded once and stored once per register of iterations; the array keeps its layout |
| a lookup at a computed index: `table[k]` | a gather (read only; a write there is not the iteration's) |
| a call of a Goose function | its body, inlined |
| `std`'s `min`, `max`, `clamp` and `abs`, which are Goose functions | a compare and a select |
| `sqrt`, `floor`, `ceil`, `trunc`, `abs` of a float, `binary`'s bit casts | one vector instruction each |
| any other `extern pure fn`: `sin`, `exp`, `pow` | the C function, called once per lane |

Slices, optionals, enums with payloads and references are fine in a body
as long as they are the same for every iteration (a captured slice, say).
A value of such a type that differs between iterations either makes its
statement run one lane at a time, or keeps the loop from being lowered at
all ([below](#when-a-loop-is-not-lowered)).

### Exactness

Each lane computes the same result as the scalar operation. Floating-point
addition, subtraction, multiplication, division, and square root round
identically at every vector width, and Goose never implicitly fuses a
multiply and add. Integers wrap at their declared width, and
float-to-integer conversions match scalar conversions. Because the lowered
loop produces the exact same bits as the plain loop, tail iterations, debug
builds, and `goose run` can fall back to scalar execution without changing
results. The only exceptions are `math.mul_add`, `reduce var`
accumulations, and NaN signs and payloads (which C compilers do not
guarantee to preserve even across builds of a plain loop).

An invalid `chunk_at` partition can abort at the start of a nonempty
marked loop, before any iteration runs, even if a guard would skip every
call. If several iterations would abort, the program aborts and which
failure it reports is unspecified, for lanes and for threads alike.

### Asking the compiler what it did

`--simd-report`, on `goose build` or `goose check`, prints a line for each
`simd for` in the program:

```
goose check --simd-report render.goose
```
```
render.goose:20: simd for: lowered, unit 32
render.goose:20: simd for: entry test: the loop's own range within 2^30; past that, the same loop with those values in 64-bit lanes
render.goose:52: simd for: lowered, unit 32
render.goose:52: simd for: a call per lane (line 57): `sin` is an extern fn the lanes have no operation for
render.goose:52: simd for: 64-bit lanes (line 61): a float cast to i64 has no bound: `as i32` keeps it in one register
render.goose:52: simd for: lane by lane (line 66): a declaration of several values, or of a reference, that differ between iterations (line 66)
render.goose:88: simd for: lowered, unit 32
render.goose:88: simd for: a reduction: lanes from AVX2 up, but not under clang, whose own vectors are as fast here
render.goose:95: simd for: not lowered: a defer in the body (line 96)
```

* **`lowered, unit 32`**: the body runs in lanes of 32 bits, so
  `register width / 32` iterations at a time. The unit is the width of the
  narrowest number that differs between iterations, but not less than a
  quarter of the widest.
* **`entry test`**: a value the compiler wants to narrow to 32-bit lanes
  has a bound known only at run time (here, the loop length). It checks the
  bound once before entering the loop and emits a fallback copy for larger
  values. No action is needed.
* **`a call per lane`**: a C function with no vector form, called once per
  lane. This preserves correctness, but is usually the slowest operation in
  the loop ([section 4](#4-what-is-fast)).
* **`64-bit lanes`**: an integer that requires two registers while the rest
  of the loop uses one, along with the reason and line number.
* **`lane by lane`**: a statement without a vector lowering, executed one
  lane at a time as scalar code while the rest of the loop stays lowered.
* **`a reduction`**: where the loop, which accumulates into a variable of the
  enclosing function, runs in lanes. Elsewhere the C compiler gets the plain
  loop ([sums, extremes and counts](#78-sums-extremes-and-counts)).
* **`not lowered`**: the loop runs as a plain loop, along with the reason.

### When a loop is not lowered

When Goose does not lower a `simd for` itself, it emits a plain loop
annotated to tell the C compiler that iterations are independent. The C
compiler's auto-vectorizer can then optimize it, which is often enough for
straight-line arithmetic on `a[i]` without data-dependent loops. The
program remains correct either way. Currently, Goose falls back to the C
compiler for:

* an integer reduction of table lookups with little other work, as in
  `t += table[x]`, which is faster one element at a time
  ([sums, extremes and counts](#78-sums-extremes-and-counts));
* a reduction whose every statement would run lane by lane;
* a `match` on a value that differs between iterations, with a `break`,
  `continue` or `return` in an arm;
* a jump that skips part of an expression, as in
  `out[i] = if skip[i] { continue; } else { i };`, where some lanes
  skip the store;
* a slice or chunk that differs between iterations (`a.chunk(i, n)` in a
  `simd for`);
* an index variable that is given a type of its own, as in
  `simd for x, i: u32 in xs`;
* a `defer` in the body;
* elements that are not numbers, bools or structs of them.

---

## 4. What is fast

A lowered loop is fastest when every lane does useful work on every
instruction. The main factors that reduce throughput, roughly from largest
to smallest effect, are:

**Register width.** SSE2 provides four `f32` lanes, AVX2 eight, and AVX-512
sixteen. By default, a `simd for` uses the widest instruction set the CPU
supports, and register width has the largest impact on speed
([section 5](#5-hardware-and-c-compilers)).

**Calls into C.** `sin`, `cos`, `exp`, `log`, `pow`, and similar functions
come from the C math library and are called once per lane, so loops
dominated by them gain little. Writing the function in Goose (for example,
as a polynomial or an interpolated lookup table) allows it to be inlined
and vectorized, and produces identical results across platforms
([a math function written in Goose](#77-a-math-function-written-in-goose)).

**Wide integers.** Goose's integer is 64 bits, and a loop of `f32`s has
32-bit lanes, so an `i64` that differs between iterations takes two
registers and slower instructions. The compiler narrows such a value to
32 bits wherever it can prove the value fits: a counter bounded by the
loop's condition (`while k < 256`), an index masked or reduced (`h & 255`),
a `min` or `clamp` against constants, a value read from a `const` table.
The loop's own index costs nothing at any size. What it cannot bound is a
float converted to `i64`:

```
let ix = floor(x) as i64;      // 64-bit lanes: nothing says how large x is
let ix = floor(x) as i32;      // one register
```

The report names each such line. Declaring counters and coordinates of a
hot loop `i32` in the first place has the same effect.

**Divergent loops.** In a `while` loop whose trip count depends on the
data, the entire vector runs until its slowest lane finishes. The speedup
therefore falls below the lane count depending on how much trip counts vary
within a register: neighbouring Mandelbrot pixels usually take similar
iteration counts, while random Collatz sequences do not. Sorting or
bucketing inputs by expected cost helps when feasible.

**Lookups.** `table[k]` at a computed index compiles to a gather: a single
instruction on AVX2 and AVX-512 (still roughly the cost of `W` separate
loads), and one scalar load per lane on SSE2 and NEON. Each lookup also
needs a bounds check unless the compiler can prove `k` is in range. Bounds
checks are eliminated for an `assert` on the table length before the loop,
an index clamped or masked inside the loop, or values read from a `const`
table used to index another table. `goose --bce-lines` shows which checks
remain ([a lookup table](#74-a-lookup-table-with-interpolation)).

**Arrays of structs.** Accessing fields of `ps[i]` through `for &p in ps`
loads each touched field once and stores it once per vector register,
keeping intermediate work in registers. Because the same field across
consecutive structs is not contiguous in memory, this is still slower than
a contiguous load. Hot per-field data is faster when stored as separate
arrays, one per field.

**Mixed widths.** The narrowest varying numeric type determines the lane
count, so wider types span multiple registers: in a loop over bytes with
`f32` temporaries, each float occupies four registers and every float
operation takes four instructions. This works well for loops that mostly
move bytes, but hurts loops that mostly compute in floats; in that case,
convert the input to `f32` in a prior pass.

**Statements that run lane by lane.** `--simd-report` lists these. The most
common cause is calling a function with multiple return values
(`let a, b = f(x);`); splitting it into two single-result functions allows
both to be lowered.

**Short and long branches.** For a short `if`, both branches execute for
every lane, which avoids branch mispredictions when lanes frequently
diverge. A long branch is skipped when no lane is active, at the cost of a
branch test, which is faster when entire registers take the same path. The
compiler chooses based on the branch's size. If a long branch is triggered
by just one lane in almost every register, all lanes pay for it; moving the
rare path to a separate pass over only the affected elements avoids this.

Unlike C auto-vectorization, `simd for` does not require straight-line
code. Data-dependent loops, early `continue`s, nested `if`s with stores,
and function calls are all lowered.

---

## 5. Hardware and C compilers

### Lanes per register

| Instruction set | Register | `f32`, `i32` | `f64`, `i64` | `u8` | Has |
|---|---|---|---|---|---|
| SSE2: every x86-64 CPU | 128 bits | 4 | 2 | 16 | no blend, no gather |
| NEON: every arm64 CPU | 128 bits | 4 | 2 | 16 | blend; no gather |
| AVX2: most x86-64 CPUs of the last ten years | 256 bits | 8 | 4 | 32 | blend, gather |
| AVX-512: some recent Intel and AMD CPUs | 512 bits | 16 | 8 | 64 | masks, gather |

### Which of them a loop gets

By default, a loop runs at the widest instruction set the CPU supports,
with no extra build flags required. On x86-64, any function containing a
`simd for` is compiled for SSE2, AVX2, and AVX-512, and each call
dispatches to the widest version available at run time. The rest of the
program targets SSE2 so the binary runs on any x86-64 CPU.

Versioning applies to whichever function holds the loop after inlining: if
a small function with a `simd for` is inlined into its caller, the caller
is versioned instead. A `par for` body is compiled as its own function, so
a `simd for` nested inside a `par for` runs at full width on every thread.
Dispatching to the right version takes a single check per call, which is
negligible compared to the loop itself. A
[`simd fn`](reference.md#17-functions) enables the same multiversioning for
a function without a `simd for` whose plain loops are vectorized by the C
compiler.

The cost is code size, since each versioned function is included three
times. If you know the target machines, pass `--simd` to `goose build` to
disable runtime dispatch and shrink the binary:

| Option | The program is compiled for | Versions | It runs on |
|---|---|---|---|
| none (`--simd sse2+`) | SSE2 | AVX2 and AVX-512, picked at run time | every x86-64 CPU |
| `--simd avx2+` | AVX2 | AVX-512, picked at run time | CPUs with AVX2 |
| `--simd avx2` | AVX2 | none | CPUs with AVX2 |
| `--simd avx512` | AVX-512 | none | CPUs with AVX-512 |
| `--simd native` | the widest this machine has | none | this machine and ones like it |
| `--simd sse2` | SSE2 | none | every x86-64 CPU |

Specifying a level above SSE2 also passes the corresponding flag to the C
compiler (`/arch:AVX2`, `-mavx2`), compiling the entire program for that
target; on a CPU that lacks it, the program exits at startup with an error
message. On arm64, NEON is the only target and `--simd` has no effect.

The Mandelbrot program of
[section 7.1](#71-a-loop-inside-the-body-mandelbrot), on a 1021x768
image, on a 16-core CPU with AVX-512 (a Ryzen 9 9950X3D):

| | clang | MSVC |
|---|---|---|
| the plain `for` over the pixels, one thread | 91 ms | 87 ms |
| `simd for`, built with `--simd sse2`: 4 lanes | 48 ms | 48 ms |
| `simd for`, built with `--simd avx2`: 8 lanes | 21 ms | 21 ms |
| `simd for`, the default build: AVX-512 picked at run time, 16 lanes | 12.6 ms | 17.3 ms |
| with the `par for` over the rows around it, 29 threads | 0.9 ms | 1.2 ms |

### By C compiler

| C compiler | A lowered `simd for` | Versions |
|---|---|---|
| clang and gcc, x86-64 | yes | AVX2 and AVX-512, of every function with a `simd for` and every `simd fn` |
| MSVC, x64 | yes | AVX2 and AVX-512, of every function with a lowered `simd for` |
| clang and gcc, arm64 | yes, in NEON's 128 bits | none needed: NEON is the baseline |
| MSVC, arm64 | no: the plain loop | no |
| `goose run` (the in-process compiler) | no: the plain loop | no |
| any, in a debug build (`--debug`, `-g`) | no: the plain loop | no |

MSVC cannot compile one function for a wider instruction set than the rest
of its file, so a version there is wider only in the loops the compiler
lowered itself. A `simd for` it [left to the C compiler](#when-a-loop-is-not-lowered),
and a `simd fn`, run at the level the program is compiled for under MSVC,
which `--simd avx2` raises.

### What to expect

Speedups of the lowered loop over the same loop without `simd`, for the
benchmark kernels of `bench/spmd` (its `RESULTS.md` has every row and the
machine), built by clang:

| Kernel | What is in the body | SSE2 | AVX2 | AVX-512 |
|---|---|---|---|---|
| Mandelbrot | a `while` whose trip count depends on the data | 1.8 | 4.3 | 7.0 |
| ambient occlusion | `float3` values, `sqrt`, nested loops over a scene | 2.4 | 4.5 | 7.2 |
| options | Black-Scholes and a binomial tree in a body-local array | 1.7 | 3.0 | 5.4 |
| rayhit | ray tests over arrays of structs | 0.9 | 2.5 | 4.3 |
| noise | chained lookups in a `const` table | 1.6 | 2.3 | 6.2 |
| volume | a ray marched through a grid, `i64` coordinates | 1.3 | 2.1 | 3.1 |
| branchy | short `if`/`else` arms in a `while`, random trip counts | 0.6 | 1.4 | 1.6 |
| particles | an array of structs updated in place | 1.0 | 1.2 | 2.1 |
| stencil | straight-line arithmetic on neighbours | 1.0 | 1.0 | 0.95 |

Summary of the numbers:

* **AVX2 gives clear speedups, and AVX-512 scales further:** 1.2x to
  4.5x at 8 lanes and up to 7x at 16 lanes on loop bodies the C compiler
  leaves scalar.
* **SSE2 gains are modest, and branchy code can regress.** Four lanes
  without native blend or gather instructions have little advantage over a
  scalar loop helped by branch prediction. This is why runtime versioning
  is on by default, and why `--simd sse2` trades speed for binary size.
* **Straight-line code shows little change,** because the C compiler
  already auto-vectorizes the plain loop.
* **Speedups stay below the raw lane count** due to memory overhead and
  idle lanes in divergent branches.
* **C compilers vary.** MSVC matches clang on most of these
  kernels, trails significantly on volume, noise, and particles, and is
  slower than its own scalar loop on particles. gcc is within 20% of clang
  on most kernels. Against the same kernels written in ISPC (a dedicated
  SPMD compiler), Goose with clang is comparable, matching or beating ISPC
  on 7 of 10 kernels at AVX2.

---

## 6. `par for`: threads

```goose
import std;

let P = 8;                                       // partitions: a chunk of the input each
let BINS = 4;

// A histogram cannot be one loop of independent iterations: two elements
// may land in one bin. Each partition counts into its own row of bins, and
// the rows are added up afterwards.
fn histogram(xs: const u8[:], counts: i64[:]) {
    assert(counts.len == BINS);
    var rows: i64[>..] = [];
    rows.resize(P * BINS, 0);
    par for k in P {
        let row = rows.chunk(k, P);              // this iteration's BINS counters
        for x in xs.chunk(k, P) { row[x >> 6]++; }
    }
    for k in P { for b in BINS { counts[b] += rows[k * BINS + b]; } }
}

fn main() {
    var xs: u8[>..] = [];
    for i in 1000 { xs.push(((i * i) % 251) as! u8); }
    var counts: i64[>..] = [];
    counts.resize(BINS, 0);
    histogram(xs, counts);
    print(counts);
}
```
```
[256, 328, 184, 232]
```

A `par for` cuts its range into contiguous runs, one per thread, and the
threads of the program's pool run them while the calling thread runs one
itself and then waits for the rest. Nothing is copied: the threads read
the caller's arrays where they are and write the parts they own.

**Overhead.** Dispatching a loop to the thread pool takes a few
microseconds when worker threads are awake, and up to a millisecond on a
busy machine when threads need to be scheduled. Loops with less than about
a millisecond of single-threaded work therefore run slower under `par for`,
sometimes much slower. Use `par for` for coarse work like rendering a
frame, scanning a million rows, or running a simulation step; use
`simd for` or a plain `for` for a single row, an inner loop, or a few
thousand additions.

**Scaling.** Compute-bound loops scale roughly with the number of cores.
Memory-bound loops, such as copying or summing a large array, are limited
by memory bandwidth and may gain little from extra threads.

**The thread pool.** The pool is initialized on the first `par for` with
one fewer thread than logical CPUs, minus one more for every 16 logical
CPUs (29 on a 32-CPU machine), leaving headroom so OS tasks do not preempt
workers. Setting `GOOSE_THREADS=n` overrides the total thread count,
including the calling thread. `GOOSE_THREADS=1` runs every `par for` on the
calling thread, which lets you verify that threading does not affect
program output.

**Nesting.** A `par for` reached from inside another `par for` (directly or
through a function call) runs sequentially on the current thread. A
function containing a `par for` can be called from anywhere, and only the
outermost loop spawns parallel work.

**Full scalar body.** Unlike `simd for`, a `par for` body runs as ordinary
scalar code on each thread. It can contain any loops and call recursive
functions or `simd fn`s, as long as it uses fixed-size locals and has no
side effects ([section 2](#2-what-a-body-may-do)).

### Partitions

The one-iteration-one-element form (`par for &x in xs`) is the simple
case. More often an iteration needs a piece of an array to itself: a row,
a block, a set of counters. `chunk` and `chunk_at` give it one:

* `a.chunk(k, n)` is the `k`-th of `n` contiguous runs of `a`, as equal in
  length as the length allows. In a `par for k in n` body it is the
  iteration's own, and may be written. `counts.chunk(j, h)` of an image of
  `w * h` values is row `j`.
* `a.chunk_at(bounds, k)` is the run from `bounds[k]` to `bounds[k + 1]`,
  for partitions the program computes: lines of a text, the rows of a
  sparse matrix, work divided by cost and not by count
  ([uneven partitions](#711-uneven-partitions)).

An array is owned one way within a loop, by its elements or by the chunks
of one partition, and the count or the bounds must be the same for every
iteration. Read-only chunks of the same array at the iteration's index
must also use the same partition.

For `a.chunk_at(bounds, k)` with the loop index `k`, bind `a` and `bounds`
outside the loop. Goose can then check the whole partition once before a
nonempty marked loop, even if a guard skips every call. A struct field
such as `p.bounds` works too. A slice expression or a function call in
place of `bounds` can cost a full scan each time. Each call still checks
that `k` names a run.

The iterations of the histogram above are the partitions, not the
elements: `P` iterations, each a plain loop over its share of the input.
That is the usual form of a `par for` over a large array.

### `par simd for`

`par simd for` combines both: it splits the range across threads and
vectorizes each thread's chunk with SIMD lanes. It is a shorthand for
element-wise loops over large arrays, such as
`par simd for &y, i in ys { y = a * xs[i] + y; }`. Each thread's range is
lowered like a `simd for` (including `if`s and inner loops) and appears the
same way in `--simd-report`. For one million elements with an inner `while`
of up to 256 steps each (best of several runs on 32 logical CPUs):

| | clang | MSVC |
|---|---|---|
| `simd for` | 32.9 ms | 42.9 ms |
| `par simd for` | 2.5 ms | 3.2 ms |
| `par for` over 64 chunks, a `simd for` in each | 2.3 ms | 3.8 ms |

Nest the two loops explicitly when each outer iteration is a natural unit
of work, such as an image row or a block with its own scratch space, as in
[Mandelbrot](#71-a-loop-inside-the-body-mandelbrot) below.

---

## 7. Examples

Each of these is a complete program, checked with the documentation. The
bodies are lowered to lanes as written unless the text says otherwise.

### 7.1 A loop inside the body: Mandelbrot

Each pixel iterates until it escapes, a different number of steps for
each. The pixels of a row are a `simd for`, which runs at the CPU's widest
register, and the rows are a `par for` around it, spread over the threads;
row `j` of the image is the `j`-th of `H` chunks of the output.

```goose
import std;

let W = 60;
let H = 16;
let MAXITER: i32 = 200;

// How many steps each pixel takes to leave the circle of radius 2.
fn mandelbrot(counts: i32[:]) {
    assert(counts.len == W * H);
    let dx: f32 = 3.2 / W;
    let dy: f32 = 2.4 / H;
    par for j in H {
        let cy: f32 = -1.2 + (j + 0.5) * dy;
        // Row j is this iteration's run of counts.
        simd for &count, i in counts.chunk(j, H) {
            let cx = -2.2 + i * dx;
            var zr = cx;
            var zi = cy;
            var k: i32 = 0;
            while k < MAXITER && zr * zr + zi * zi <= 4.0 {
                let t = zr * zr - zi * zi + cx;
                zi = 2.0 * zr * zi + cy;
                zr = t;
                k += 1;
            }
            count = k;
        }
    }
}

fn main() {
    var counts: i32[>..] = [];
    counts.resize(W * H, 0);
    mandelbrot(counts);
    let shades = " .:-=+*#%";
    for j in H {
        var line: u8[>..] = [];
        for i in W {
            let k = counts[j * W + i];
            line.push(if k == MAXITER { '@' } else { shades[min(k / 3, 8)] });
        }
        print(line);
    }
}
```
```
                                 ..........                 
                            .........::#%:.....             
                         ..........:-%@@%+:.......          
                     ........:=--:*-=+@@@=---:::-..         
                  ..........::-#%@@@@@@@@@@@@@@@%....       
          .......:-:::=:::::=%@@@@@@@@@@@@@@@@@@+=:...      
      ..........::-+@@@@@@==@@@@@@@@@@@@@@@@@@@@@*....      
    ........:::-%%@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@+:.....     
    ........:::-%%@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@+:.....     
      ..........::-+@@@@@@==@@@@@@@@@@@@@@@@@@@@@*....      
          .......:-:::=:::::=%@@@@@@@@@@@@@@@@@@+=:...      
                  ..........::-#%@@@@@@@@@@@@@@@%....       
                     ........:=--:*-=+@@@=---:::-..         
                         ..........:-%@@%+:.......          
                            .........::#%:.....             
                                 ..........                 
```

A 60x16 image is far too small to benefit from `par`, but this is the right
layout for larger images; timings at 1021x768 appear in the last row of the
table in [section 5](#which-of-them-a-loop-gets).

### 7.2 Branches and an iterative solve

The program in [section 3](#3-simd-for-how-the-body-runs): an `if` chain
that picks a rule per element, and a Newton iteration with a `break`. No
C compiler vectorizes either from the plain loop.

### 7.3 An array of structs, updated in place

`for &p in ps` binds each element for writing. The fields are loaded into
lanes, the whole update happens there, and the fields that changed are
stored back. `float3` is `vec`'s struct of three floats, and its `+` and
`*` are element-wise.

```goose
import std;
import vec;

struct Particle { pos: float3, vel: float3 }

let DT: f32 = 0.125;
let FLOOR: f32 = 0.0;

fn step(ps: Particle[:]) {
    simd for &p in ps {
        p.vel.y -= 9.75 * DT;
        p.pos = p.pos + p.vel * DT;
        if p.pos.y < FLOOR {                     // bounce, losing a quarter of the speed
            p.pos.y = 2.0 * FLOOR - p.pos.y;
            p.vel.y = -p.vel.y * 0.75;
        }
    }
}

fn main() {
    var ps: Particle[>..] = [];
    for i in 5 {
        ps.push(Particle { float3 { 1.0 * i, 1.0 + i, 0.0 }, float3 { 1.0, 0.0, 0.5 * i } });
    }
    for t in 16 { step(ps); }
    for p in ps { print(p.pos.x, " ", p.pos.y, " ", p.pos.z); }
}
```
```
2.0 0.54296875 0.0
3.0 1.1716309 1.0
4.0 0.84814453 2.0
5.0 0.60839844 3.0
6.0 2.3125 4.0
```

### 7.4 A lookup table with interpolation

Reads at a computed index are gathers. The index here comes out of a
float, which the compiler cannot bound, so the program bounds it with
`max` and `min`; together with the `assert` on the table's length that
removes every bounds check from the loop, in lanes and in the plain loop
alike. `goose --bce-lines` confirms it.

```goose
import std;

// A curve sampled at 257 points, read with linear interpolation.
fn apply(out: distinct f32[:], xs: f32[:], curve: f32[:]) {
    assert(out.len == xs.len && curve.len == 257);
    simd for x, i in xs {
        let t = min(max(x, 0.0), 1.0) * 256.0;
        let k = min(max(t as i32, 0), 255);      // 0 to 255, so k + 1 is in the table
        let f = t - k;
        out[i] = curve[k] + f * (curve[k + 1] - curve[k]);
    }
}

fn main() {
    var curve: f32[>..] = [];
    for k in 257 { let v: f32 = k / 256.0; curve.push(v * v * (3.0 - 2.0 * v)); }   // smoothstep
    let xs: f32[] = [-1.0, 0.0, 0.1, 0.25, 0.5, 0.9, 1.0, 2.0];
    var out: f32[>..] = [];
    out.resize(xs.len, 0.0);
    apply(out, xs, curve);
    print(out);
}
```
```
[0.0, 0.0, 0.028008796, 0.15625, 0.5, 0.9719912, 1.0, 1.0]
```

### 7.5 Neighbours: a stencil

`blur` in [section 2](#two-arrays) computes each output element from three
input elements, using `distinct` to guarantee the two slices do not alias.
Because this is straight-line code, the C compiler can vectorize the plain
loop as well once `distinct` and `simd` establish independence. For a 2D
image, the same loop runs per row with the rows above and below passed as
additional read-only slices.

### 7.6 A loop over shared data: rays against spheres

Every iteration scans the same small array. Because all lanes read the same
sphere on each step, loading a sphere is a scalar load and the inner `for`
is an ordinary loop around vector operations; only the ray, distances, and
`if`s vary per lane. The `continue` masks off lanes that miss for the rest
of that inner iteration.

```goose
import std;
import math;
import vec;

struct Ray    { origin: float3, dir: float3 }
struct Sphere { center: float3, radius: f32 }

// For each ray, the distance to the nearest sphere it hits, or -1.
fn trace(rays: Ray[:], spheres: Sphere[:], nearest: distinct f32[:]) {
    assert(nearest.len == rays.len);
    simd for ray, i in rays {
        var best: f32 = -1.0;
        for s in spheres {                       // the same spheres for every ray
            let oc = ray.origin - s.center;
            let b = dot(oc, ray.dir);
            let disc = b * b - (dot(oc, oc) - s.radius * s.radius);
            if disc < 0.0 { continue; }          // this ray misses this sphere
            let t = -b - sqrt(disc);
            if t > 0.0 && (best < 0.0 || t < best) { best = t; }
        }
        nearest[i] = best;
    }
}

fn main() {
    let spheres: Sphere[] = [
        Sphere { float3 { 0.0, 0.0, 5.0 }, 1.0 },
        Sphere { float3 { 2.0, 0.0, 9.0 }, 2.0 },
    ];
    var rays: Ray[>..] = [];
    for k in 6 {
        let x: f32 = 0.5 * k - 0.5;
        rays.push(Ray { float3 { x, 0.0, 0.0 }, float3 { 0.0, 0.0, 1.0 } });
    }
    var nearest: f32[>..] = [];
    nearest.resize(rays.len, 0.0);
    trace(rays, spheres, nearest);
    print(nearest);
}
```
```
[4.1339746, 4.0, 4.1339746, 5.0, 7.063508, 7.0]
```

### 7.7 A math function written in Goose

`wave_libm` calls C's `sin` once per lane, as flagged by `--simd-report`.
`wave` calls a Goose implementation that is inlined and vectorized across
all lanes as a `floor`, two selects, and a polynomial. It also produces
identical results on every platform, whereas C math libraries can differ in
the last bit.

```goose
import std;
import math;

// sin(x) to about five digits, from one period folded to [-1/4, 1/4] turns
// and an odd polynomial there.
fn sine(x: f32) -> f32 {
    let t = x * 0.15915494;                      // turns
    var f = t - floor(t + 0.5);                  // -1/2 .. 1/2
    if f > 0.25 { f = 0.5 - f; } else if f < -0.25 { f = -0.5 - f; }
    let a = f * 6.2831855;                       // back to radians, -pi/2 .. pi/2
    let a2 = a * a;
    return a * (1.0 + a2 * (-0.16666667 + a2 * (0.008333334 + a2 * (-0.0001984127 + a2 * 0.0000027557319))));
}

fn wave(out: f32[:], freq: f32) {
    simd for &y, i in out { y = sine(i * freq); }
}

fn wave_libm(out: f32[:], freq: f32) {
    simd for &y, i in out { y = sin(i * freq); }
}

fn main() {
    var a: f32[>..] = [];
    var b: f32[>..] = [];
    a.resize(1000, 0.0);
    b.resize(1000, 0.0);
    wave(a, 0.037);
    wave_libm(b, 0.037);
    var worst: f32 = 0.0;
    for x, i in a { worst = max(worst, abs(x - b[i])); }
    print(a[..4]);
    print("within 0.00001 of sin: ", worst < 0.00001);
}
```
```
[0.0, 0.03699156, 0.073932484, 0.1107722]
within 0.00001 of sin: true
```

### 7.8 Sums, extremes and counts

This example uses all reduction forms: a float sum and min/max bounds
declared `reduce var`, plus an integer count in a plain `var`. The
resulting mean is identical across machines and thread counts, though it
may differ slightly from a sequential loop over the same values.

```goose
import std;
import math;

struct Stats { mean: f64, lo: f64, hi: f64, outliers: i64 }

fn stats(xs: const f64[:], limit: f64) -> Stats {
    reduce var total = 0.0;                      // a float sum, in a fixed order that is not the loop's
    reduce var lo = xs[0];
    reduce var hi = xs[0];
    var outliers = 0;                            // an integer count: exact in any order
    par simd for x in xs {
        total += x;
        lo = min(lo, x);
        hi = max(hi, x);
        if abs(x) > limit { outliers++; }
    }
    return Stats { total / xs.len, lo, hi, outliers };
}

fn dot(a: const f32[:], b: const f32[:]) -> f32 {
    assert(a.len == b.len);
    reduce var sum: f32 = 0.0;
    simd for x, i in a { sum += x * b[i]; }
    return sum;
}

fn main() {
    var xs: f64[>..] = [];
    for i in 1000 { xs.push(sin(i * 0.1) * (1.0 + i % 7)); }
    let s = stats(xs, 6.0);
    print(s.mean, " ", s.lo, " ", s.hi, " ", s.outliers);
    let a: f32[] = [1.0, 2.0, 3.0, 4.0];
    let b: f32[] = [0.5, 0.25, 2.0, 1.0];
    print(dot(a, b));
}
```
```
0.006369249031299351 -6.973152261850884 6.998792306030929 50
11.0
```

Accumulations in a `simd for` run in lanes wherever that was measured to be
faster than the C compiler's own vectors, and the result is the same bits
either way:

* **Float reductions** run in lanes from AVX2 up when the lane unit is 64
  bits or the body does little beyond table lookups. Other float reductions
  run in lanes even at SSE2. A plain `f32` sum or dot product runs 1.3 to 6
  times as fast as without lanes, depending on the C compiler.
* **Integer reductions with a loop in the body** run in lanes from AVX2 up.
* **Other integer reductions** run in lanes from AVX2 up under MSVC and gcc,
  where a minimum, a count or a sum under an `if` mostly gains 2 to 20
  times. clang vectorizes these just as well by itself and gets the plain
  loop.
* **Integer sums of table lookups** (`t += table[x]`) stay scalar unless the
  body does more with what it reads.

One case to avoid is a loop that clears one bit at a time to count them
(`while v != 0 { v &= v - 1; n++; }`): C compilers turn the plain loop into a
bit count, and the lanes do not, so use a plain `for` there.
`bench/spmd/REDUCTIONS.md` has the measurements.

### 7.9 A histogram by partition

See the program at the top of [section 6](#6-par-for-threads). Because
multiple elements can land in the same bin, each partition accumulates into
its own private array of counters, and the per-partition totals are summed
after the loop.

### 7.10 A loop that is not independent: a running sum

Each element of a running sum depends on the previous one, so the loop
cannot be parallelized directly. Instead, split it into three passes: sum
each partition in parallel, compute the starting offsets from those `P`
totals sequentially, and compute each partition's running sum in parallel
from its offset.

```goose
import std;

let P = 4;

fn running_sum(xs: i64[:]) {
    var starts: i64[>..] = [];
    starts.resize(P, 0);
    par for k in P {
        var s = 0;
        for x in xs.chunk(k, P) { s += x; }
        starts[k] = s;
    }
    var before = 0;
    for &s in starts { let own = s; s = before; before += own; }
    par for k in P {
        var s = starts[k];
        for &x in xs.chunk(k, P) { s += x; x = s; }
    }
}

fn main() {
    var xs: i64[>..] = [];
    for i in 10 { xs.push(i + 1); }
    running_sum(xs);
    print(xs);
}
```
```
[1, 3, 6, 10, 15, 21, 28, 36, 45, 55]
```

Many seemingly sequential loops can be split this way: a parallel pass
computing a small summary per partition, a short sequential step over those
summaries, and a final parallel pass applying them.

### 7.11 Uneven partitions

Lines differ in length, so `bounds` holds the start of each line and one
past the last. Before splitting the work, `capitalize_lines` checks once
that the bounds never decrease and lie between zero and `text.len`
inclusive. Each iteration then checks its own index in constant time.
Together the checks take linear time in the number of lines.

```goose
import std;

fn capitalize_lines(text: u8[:], bounds: const i64[:]) {
    par for k in bounds.len - 1 {
        let line = text.chunk_at(bounds, k);     // this iteration's line
        if line.len > 0 && line[0] >= 'a' && line[0] <= 'z' { line[0] -= 32; }
    }
}

fn main() {
    var text: u8[>..] = "one line\nanother\n\nlast";
    var bounds: i64[>..] = [0];
    for c, i in text { if c == '\n' { bounds.push(i + 1); } }
    bounds.push(text.len);
    capitalize_lines(text, bounds);
    print(text);
}
```
```
One line
Another

Last
```

---

## 8. A checklist

* Write the plain loop first and verify it, then add the qualifier.
* Bind what you write: `for &x in xs`, `a[i]` at the loop index, or a
  chunk. Mark the written parameter `distinct` when reading another
  parameter of the same element type at arbitrary indices.
* Run `goose check --simd-report` and check every line that is not
  `lowered`.
* Match numeric widths in hot loops: `f32` with `i32`, `f64` with `i64`.
  Use `as i32` when converting a float to an index or counter.
* Avoid C math library calls in hot `simd for` bodies.
* Use `par` only for loops with at least ~1 ms of work; use `simd` on
  loops of any size.
* For large arrays, nest a `simd for` inside a `par for` over partitions or
  rows.
* When targeting known hardware, build with `goose build --simd native` (or
  a specific ISA level) to skip multiversioning and minimize binary size.
* When debugging a suspect result, run with `GOOSE_THREADS=1` or under
  `goose run`: both execute the loop sequentially and should produce
  identical output.

---

## 9. What is not there yet

Parallel loops are still being developed. None of the limitations below
affect correctness, only performance:

* **Vectorized `sin`, `exp`, `log`, and `pow`.** These currently call the C
  math library once per lane ([section 4](#4-what-is-fast)).
* **Scatters.** Writes at computed indices are disallowed in both
  `simd for` and `par for` by design to prevent data races. Partitioning
  handles the common cases.
* **MSVC on arm64 and `goose run`** fall back to plain loops.
* **Unsupported constructs** that prevent lowering: a `match` on a varying
  value with a jump in an arm, a slice that varies across iterations, an
  index variable that is given a type of its own, and `defer`.

If you are familiar with ISPC, `simd for` uses the same SPMD execution
model with three differences: `uniform` versus `varying` values are
inferred rather than annotated, iteration independence is checked at
compile time rather than left to the programmer, and the loop has no
lane-level semantics (no `programIndex`, no cross-lane operations, and no
fast-math), so it matches the scalar loop's exact bit results.

---

## 10. What it costs to build

The three costs below apply to native builds with SIMD lanes. Neither
`goose check` nor `goose run` builds those lanes. For programs with
`par` loops or float reductions, `goose check` also analyzes stack use
after optimization to ensure that each loop body can run on a worker.

* **Code size.** Each versioned function with a `simd for` is emitted once
  per instruction set. The Mandelbrot program above grows by 6 KB under
  MSVC (189 KB versus 183 KB). Larger loops add more: the volume renderer
  in `bench/spmd` is 290 KB by default and 215 KB when built with
  `--simd avx512` (a single version).
* **C compile time.** Lowered SIMD code is several times larger than the
  equivalent scalar loop and is compiled once per version. The effect on
  clang and gcc is minimal, while MSVC is noticeably slower: the volume
  renderer takes 6.1 s to build by default, 2.5 s with `--simd avx512`, and
  0.9 s with scalar loops. Smaller loops have much less overhead;
  Mandelbrot builds in 0.56 s versus 0.47 s.
* **Lane-operation headers.** Because MSVC C lacks vector extensions and
  gcc's vector extensions are slow for some lane operations, those two
  compilers use x86 intrinsics from a 2.5 MB generated header shipped with
  the compiler (whereas clang only needs a few hundred lines of macros).
  Programs without a lowered `simd for` omit this header completely, and
  programs with lowered loops only include the sections for the lane widths
  they use: about 0.6 MB of C for 32-bit lanes, adding around 100 ms to a
  default MSVC build (15 ms with a single `--simd` level). Only the
  functions actually called end up in the final executable, and clang skips
  the header in the preprocessor.
