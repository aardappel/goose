# Parallel loops: `simd for` and `par for`

A `for` loop whose iterations do not depend on one another can say so with
a qualifier in front of it, and the compiler then runs the iterations side
by side: `simd` on the lanes of the CPU's vector registers, eight or sixteen
iterations at a time on one thread, and `par` on the program's threads. The
compiler checks independence before it uses it. The rules for
[reductions](#results-that-are-not-per-element) and
[exactness](#exactness) describe when results can differ from a plain loop.

This is most of a language inside a loop. The body of a `simd for` is
ordinary Goose, with `if`, `while`, `break`, structs and calls, and the
compiler turns it into vector code itself: there are no vector types to
learn, no intrinsics, and no annotation saying which values differ between
iterations. This document says what such a body may do, what the compiler
makes of it, what is fast and what is not, and what to expect from
different CPUs and C compilers, and then shows the range of loops it
covers by example.

[Reference §22](reference.md#parallel-loops-par-for-and-simd-for) is the
short version, [spec §11.3](goose_spec.md#113-parallel-loops-simd-for-par-for-par-simd-for)
has the rules as the compiler applies them, and
[design/child_threads.md](design/child_threads.md) has the reasons and the
measurements.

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

Without `simd` this is a loop over the pixels. With it, the
compiler has checked that no iteration reads what another writes, and
emits the body for a whole register of pixels at a time: four under SSE2,
eight under AVX2, sixteen under AVX-512. The `min` is a function of the
standard library with an `if` in it; in the loop it is a compare and a
select per register, with no branch.

The qualifiers go in front of any form of `for`:

| Loop | Where the iterations run |
|---|---|
| `simd for` | on the calling thread, a register of iterations at a time |
| `par for` | on the program's thread pool, in contiguous runs, one per thread; the calling thread takes one too |
| `par simd for` | both: runs on threads, lanes within each run |

Three things hold for all of them, and the rest of this document follows
from them.

**Each iteration computes what the plain loop computes.** The usual
arithmetic and bounds checks still apply. If several iterations fail,
any one of them may report the error. A reduction can group operations
differently, which can change float rounding or trigger a debug integer
overflow at a different partial sum.

**The qualifiers are permissions.** Where lanes or threads are not available,
the loop runs as written: under `goose run`, whose in-process C compiler
has neither; in a debug build, for the lanes; and with `GOOSE_THREADS=1`,
for the threads.

**The claim is checked.** "Independent" has a precise meaning
([section 2](#2-what-a-body-may-do)), and a body that does not meet it is
a compile error that says which line reaches across iterations. Nothing a
marked loop can do at run time is undefined: there is no race to find
later and no second lane writing the same element.

Which qualifier to use is a matter of how much work the loop has:

* `simd` costs nothing to enter, so it suits a loop of any size: a
  thousand pixels, one row, a small array of particles.
* `par` hands the work to other threads, which costs microseconds, so it
  suits a loop with at least about a millisecond of work in it: a frame, a
  million rows, a simulation step. On a smaller loop it is slower than the
  plain loop ([section 6](#6-par-for-threads)).
* The usual shape of a large computation is both, nested: `par for` over
  rows or blocks, and a `simd for` over the elements of each
  ([Mandelbrot](#71-a-loop-inside-the-body-mandelbrot) below).

---

## 2. What a body may do

An iteration may read anything and may write only what is its own. That
is the whole rule; the details say what "its own" is.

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

`a[i + 1]` and `a[j]` are not the iteration's, even where the program can
see that no two iterations would collide, and neither is a slice taken in
the body. The compiler does not try to prove such writes apart: the rule
is by form, which is what makes it predictable. The index is read-only in
the body, through a reference too, since it says which element is the
iteration's. A reference or slice
stored in an owned element points wherever it was made to point, so
writing through it is refused as well, by `=`, by `++` and by anything
else that writes.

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

This loop is not independent at all: each iteration reads what the one
before it wrote. A loop like this stays a plain `for`, or is rearranged
([a running sum](#710-a-loop-that-is-not-independent-a-running-sum)
below).

### Two arrays

An array the iterations write is read only at the iteration's own index,
by the body and by any function it calls: a helper that reads a captured
array or a global is that read, made where the helper is called.
Any other array may be read anywhere, at `src[i - 1]` or `table[k]`, as
long as it is a different array. Two local arrays are known to be
different. So are two parameters of different element types, a `u8[:]`
and an `i64[:]`: an array of the one is never an array of the other. Two
parameters of one element type are not: they may be the same array, or
two views of one that start at different elements, so a function that
writes one of them in a marked loop and reads the other marks one of them
`distinct`:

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

`distinct` keeps the arguments separate throughout the call. Both
`blur(a, a)` and `blur(a[1..], a)` are errors at the call. If another
argument is an array of tables, storing `out` into `tables[0].values`
would let the loop read through that field while writing `out`. The
compiler rejects the store even if a helper or callback makes it, even
if the field is restored, and even outside the loop. Setting the field
on a local copy of the table is fine.

Types keep two parameters apart where neither element type can hold a
value of the other. A `Particle[:]` beside an `f32[:]` may be one array if
a `Particle` has an `f32[3]` in it, the second being a slice of one
particle's field, so that pair needs `distinct` as two `f32[:]` do. A
global read in the body counts as a parameter would: one of a type the
written parameter could be a view of may be the same array, and `const`
on a global nothing writes settles that. And one slice is not told apart
by its type at all: a `bytes_of` view is the bytes of an array of any
type, so a `u8[:]` that may be one, which the compiler keeps track of, is
taken to be possibly the same array as any other.

### Functions the body calls

A function called from the body is held to the same rule, by what the
compiler knows of it:

* What the iteration owns it may hand on to be written: `update(ps[i])`,
  `fill(out.chunk(i, n))`. Anything captured arrives read-only.
* What the function reads counts as read where it is called, at any
  index: the captured variables and globals it names, and what it reaches
  through references, those held in what it is handed and those it finds
  in a global. A helper that sums an array the iterations write is an
  error at the call.
* It does not write through a reference or slice held in what it is
  handed, even when the argument is the iteration's own element: the
  element is the iteration's, the array its `buf: u8[:]` field views is
  not. Declare such a field `const` where the function only reads it;
  nothing can then be written through it, and the function may write the
  element's other fields.
* A reference or slice the function returns is the iteration's to write
  only where it lies inside an argument that was: `first(out.chunk(i, n))`
  is, a slice the function found in a global or loaded out of a field is
  not.
* A `recursive` function is taken to do what any function of its cycle
  does, and to write through whatever references it is handed.

A nested function, or a block passed to a function, may name variables of
the function around it. Those count as the variables they are: a nested
function that writes one is an error where the body calls it, and a
parameter of the function with the loop may be the same array as such a
variable whatever is `distinct`, which only compares the arguments of one
call. Pass the variable as a parameter too.

The fields of a root struct are arrays of their own: a loop may write
`w.pos[i]` and read all of `w.vel` and `w.dt`.

### A loop inside another

A marked loop may be written in the body of another, most often a
`simd for` over a row inside a `par for` over the rows. Each is checked
with its own index, and the inner loop is also a part of the outer loop's
body, so what it reads and writes counts for the outer loop too:

* The inner loop writes at its index only into what an iteration of the
  outer loop owns: a chunk that iteration took, the outer loop's `for
  &row` element, the element at the outer index (`grid[j][i]`), an array
  the outer body declares. `out[i]` in the inner loop, with `out` captured
  by both loops, is an error: every iteration of the outer loop would
  write those same elements.
* What the inner loop reads of a captured array, the outer loop's body
  reads. If the outer loop's iterations write that array, the read has to
  be of the iteration's own part of it.
* A reduction of the inner loop on a variable from outside both loops is
  the outer loop's reduction too.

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
* A float declared `reduce var` and updated with `+=`, `-=` or `*=`. Float
  addition does care about order, and the mark says you accept an order
  that is not the loop's. It is a fixed order, the same on every machine,
  at every thread count and for all three kinds of loop, so the result is
  reproducible. Even with one iteration per block, two updates in one
  iteration combine before they reach the initial value.
* Either kind as `x = min(x, e)` or `x = max(x, e)`, with the variable
  first and `std`'s `min` and `max`. A smallest or largest value is the
  same in any order.

The order of a `reduce var` is this: the range is cut into at most 256
blocks, each block is accumulated in 16 lanes, and the lanes and then the
blocks are folded in order. The body may not read a reduction variable:
its value is final only after the loop. [Sums, extremes and counts](#78-sums-extremes-and-counts) below
has an example. A float sum that must be the sequential one goes through
an element per iteration or per chunk, added up afterwards in the
program's own order.

### What a body may not do

* **Leave the loop.** No `return`, and no `break` out of the marked loop;
  `continue` ends an iteration. Loops written inside the body break and
  continue as usual. A search for the first match is therefore not a
  marked loop; write the per-element result and scan it, or reduce with
  `min` over the matching indices.
* **Have effects besides its writes.** No `print`, no queue operations, no
  starting or waiting for workers, no `exit`, and no `extern fn` that is
  not declared `pure`. A `par` loop also excludes calls into a
  `main_thread_only` package's externs, even through a helper. `assert` and
  the checks that abort are allowed, and an abort ends the program as it
  would anywhere.
* **Render a structure.** `format` into a local `u8[..n]` takes numbers
  and strings. A struct, an array of anything else, or a value with a
  `format` overload is rendered in a builder on a data stack, which a
  body does not have; format its fields one by one.
* **Grow anything.** Captured arrays cannot be pushed to (they are
  read-only), and the body's own locals are of fixed size: numbers,
  structs, fixed arrays. The C backend puts fixed values larger than
  4096 bytes on a data stack, so keep large scratch arrays outside a
  `par` loop or a loop with a float reduction and give each iteration
  its own chunk. An iteration that produces a variable number of
  results writes them into its own chunk of a preallocated array and
  reports how many ([a histogram by partition](#79-a-histogram-by-partition)
  does the like).
* In a `simd for`, **call what cannot be inlined.** Every Goose function
  called from the body is inlined into it, whatever its size, so that the
  body is one piece of code for the lanes. A `recursive` function, a
  `simd fn`, and a call dispatched over an enum's variants cannot be, and
  are rejected there. A `par for` body may call all three.

### The messages, and what to do about them

| The compiler says | It means | Usually you want |
|---|---|---|
| `this path writes into a, which the enclosing function owns` | a write to a captured array at something other than the iteration's own index: `a[i + 1]`, `out[j * w + i]`, `bins[x >> 6]` | to bind the element with `for &x`, or take the iteration's chunk (`out.chunk(j, h)` is row `j` of an image); for writes that really collide, such as a histogram's, a chunk of private counters per iteration |
| `src may alias parameter dst, which the iterations of this simd for write`, or `dst and src are both owned at the iteration's index ..., but may view the same storage` | one parameter is written and another is read, and the two might be one array: they have one element type, or one's elements hold the other's, or one may be a `bytes_of` view | `distinct` on one of the two |
| `out is written at the index of this simd for, which is inside a par for` | the inner loop writes an array that both loops capture, so every iteration of the outer loop would write the same elements | the outer iteration's own part of the array, taken ahead of the inner loop: `let row = out.chunk(j, h);` |
| `TABLE may alias parameter dst ...: a parameter may view a global's storage whatever is distinct` | a global is read and a parameter written, and the parameter might be a view of the global. `distinct` tells parameters apart from one another only, and a `let` global is no safer than a `var`: `let` fixes what the name stands for, not the contents | `const` on the global if nothing writes it; otherwise the global passed as a parameter, or what the loop needs of it copied into a local before the loop |
| `a may alias parameter out ...: a parameter may view a variable of the function around this one, or of the caller of a block, whatever is distinct` | a nested function or a block reads a variable of the function around it while a parameter that could be that variable's array is written | the variable passed as a parameter, `distinct` on one of the two |
| `poke writes through a reference or slice held in what its parameter h is handed, into a` | a function writes through a slice or reference stored in its argument; the argument may be the iteration's, what it points at is not | the storage itself handed to the function as the iteration's chunk or element; `const` on the field if the function only reads through it |
| `peek reads through a reference or slice loaded out of storage, into a, which the iterations ... write` | a function reads an array the iterations write, through a reference in its argument or in a global | what the function needs taken before the loop, or the iteration's own part handed to it |
| `parameter out of f is distinct, but this call may hand it storage that v holds a reference or slice into` | the call passes an array as a `distinct` parameter and, as another argument, something that holds a view of the same array | two arrays, or a function that takes the view apart itself |
| `r is storage the iterations ... write`, at `r.len` | the length is read through a reference, of an array with a length of its own (`T[..k]`) that an iteration pushes to, or of a slice an iteration assigns | the length taken before the loop, or read at the iteration's own index |
| `a is chunked as chunk(n()) in two places ..., and the count or the bounds are a call's result` | one array is chunked at two places of the body with a count that a call computes, which need not be the same twice | `let n = ...;` before the loop, and `a.chunk(i, n)` in both places |
| `format renders a P in a builder of its own, which needs a data stack` | `format` of a struct, or of a value with a format overload, in the body or in a function it calls | the fields formatted one by one, or the text made after the loop |
| `the count of a chunk must be the same in every iteration` | the count or bounds of a chunk depend on the index or on a variable of the body, directly or through a function or block that reads one | a count computed before the loop |
| `cannot write through this reference: non-writable provenance`, at a use of the loop's index | the body writes the index through a reference | a copy: `var k = i;` |
| `sum is a float variable of the enclosing function, which the iterations ... may accumulate only if it is declared reduce var` | a float sum in a marked loop | `reduce var sum = 0.0;` if a fixed order that is not the loop's will do |
| `total is a variable of the enclosing function: the iterations ... may not assign it` | a captured variable assigned outright | a per-iteration element, or a reduction |
| `return cannot leave the body`, `break cannot leave the body` | an early exit from the marked loop | a per-element result, or a plain loop |
| `cannot .push through a non-writable value` | an iteration growing a captured array | a preallocated output, written by chunk |
| `extern fn clock_ns is not declared pure` | a C function with effects, or one not yet declared `pure` | `extern pure fn` where the function is one |
| `depth is recursive, which no inliner removes` | a call in a `simd for` body that cannot be inlined | a `par for`, or the recursion turned into a loop |

---

## 3. `simd for`: how the body runs

The compiler rewrites the body to run `W` consecutive iterations at once,
each in a *lane* of a vector register. `W` is the register's width divided
by the width of the numbers in the loop: 8 for `f32` under AVX2.

Every value in the body is one of two kinds, and the compiler finds out
which. A value that is the same in every iteration, such as `gain` in the
first example or anything computed from captured values alone, stays a
single number. A
value that differs between iterations becomes a vector with a lane for
each. The loop's own index is special: lane `k` holds the first lane's
index plus `k`, so `a[i]` and `a[i + 1]` are runs of consecutive elements,
loaded and stored whole.

Control flow on a value that differs between lanes cannot branch, because
the lanes may disagree. It becomes a *mask*, the set of lanes for which
the plain loop would be executing the statement at hand:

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

* **`if` / `else`.** Short arms are computed for every lane and the
  results selected per lane, with no branch at all, as for the three-way
  `if` at the end of this body. A long arm runs under its mask and is
  skipped when no lane wants it. A store under a mask writes only the
  lanes that are on.
* **`while` and `loop`.** The loop runs until no lane is left in it. A
  lane whose condition has failed waits, keeping the values it left with,
  while the others go on. A register that holds the element 1000.0 goes
  round the Newton loop above until that lane is done, and the lanes that
  converged after five steps sit out the rest.
* **`break`, `continue`, and `return` in an inlined function** take their
  lanes out of the mask until the construct they leave has ended.
* **`&&` and `||`** evaluate both sides where the right one is harmless,
  and otherwise run the right side under the left's mask.
* **Checks.** A bounds check the compiler could not remove is one vector
  compare under the mask and one branch to the abort. A lane that is off
  never faults: a lookup or a division in a branch a lane did not take
  does not happen for that lane.

The iterations a whole register does not cover, at most `W - 1` at the end
of the loop, run the plain loop. So does everything where lanes are not
available.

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

Each lane computes the scalar operation. Floating-point addition,
subtraction, multiplication, division and square root round the same at
any vector width, and Goose never fuses a multiply with an add behind the
program's back; integers wrap at their own width; a conversion from float
to integer gives what the scalar conversion gives. So the lowered loop
leaves the bits the plain loop leaves, which is what allows the leftover
iterations, debug builds and `goose run` to run the plain loop instead
without anything changing. The exceptions are the two the language has
anyway, `math`'s `mul_add` and a `reduce var`, and the sign and payload of
a NaN, which C compilers do not keep stable even between two builds of a
plain loop.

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
render.goose:88: simd for: not lowered: a float reduction (line 88)
```

* **`lowered, unit 32`**: the body runs in lanes of 32 bits, so
  `register width / 32` iterations at a time. The unit is the width of the
  narrowest number that differs between iterations, but not less than a
  quarter of the widest.
* **`entry test`**: something the compiler would like to keep in 32-bit
  lanes has a bound known only at run time (here the loop's length). It
  tests the bound once before the loop and has a second copy of the loop
  for the case that fails. Nothing to do.
* **`a call per lane`**: a C function with no vector form, called for each
  iteration in turn. Correct, and usually the slowest thing in the loop
  ([section 4](#4-what-is-fast)).
* **`64-bit lanes`**: an integer that needs two registers where the rest
  of the loop needs one, with the reason and the line.
* **`lane by lane`**: a statement the lanes have no form for, run once per
  lane through ordinary code. The loop is still lowered around it.
* **`not lowered`**: the loop runs as a plain loop, with the reason.

### When a loop is not lowered

A `simd for` that the compiler does not lower itself is emitted as the
plain loop, with a note to the C compiler that its iterations are
independent. The C compiler's own vectorizer then does what it can, which
for a straight-line body (arithmetic on `a[i]`, no data-dependent `while`)
is often all there is to do. The program is correct either way. Today
that is the case for:

* a loop with a reduction ([section 9](#9-what-is-not-there-yet));
* a `match` on a value that differs between iterations, with a `break`,
  `continue` or `return` in an arm;
* a jump that skips part of an expression, as in
  `out[i] = if skip[i] { continue; } else { i };`, where some lanes
  skip the store;
* a slice or chunk that differs between iterations (`a.chunk(i, n)` in a
  `simd for`);
* a loop variable of an index type;
* a `defer` in the body;
* elements that are not numbers, bools or structs of them.

---

## 4. What is fast

A lowered loop is at its best when every lane does useful work in every
instruction. What takes away from that, roughly from the largest effect
to the smallest:

**The register width.** Four `f32` lanes under SSE2, eight under AVX2,
sixteen under AVX-512. A `simd for` runs at the widest the CPU has unless
the build says otherwise, and nothing else in this list moves the speed as
much; [section 5](#5-hardware-and-c-compilers) is about it.

**Calls into C.** `sin`, `cos`, `exp`, `log`, `pow` and the like are the C
library's, one call per lane. A loop that spends its time there gains
little. Write the function in Goose, as a polynomial or a table with
interpolation: it is inlined and runs in lanes, and it gives the same
digits in every build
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

**Lanes that wait.** In a `while` whose trip count depends on the data,
a register runs until its slowest lane is done. The speedup of such a
loop is below the lane count, by how much the trip counts within a
register differ: neighbouring pixels of a Mandelbrot image mostly agree,
random Collatz walks do not. Sorting or bucketing the input by expected
cost helps where that is possible.

**Lookups.** `table[k]` at a computed index is a gather: one instruction
under AVX2 and AVX-512, which costs about what `W` separate loads cost,
and a load per lane under SSE2 and NEON, which have no such instruction.
Each lookup also carries a bounds check unless the compiler can see that
`k` is in range, and it can see more than one might expect: an `assert`
on the table's length before the loop, an index clamped or masked in the
loop, the contents of a `const` table used as an index into another.
`goose --bce-lines` shows which checks remain
([a lookup table](#74-a-lookup-table-with-interpolation)).

**Arrays of structs.** Reading and writing the fields of `ps[i]` through
`for &p in ps` is cheap: each field is loaded once and stored once per
register, and everything in between is in registers. It is still more
work than a contiguous load, since the fields of consecutive elements are
not adjacent in memory. Data that is hot by field is faster as separate
arrays, one per field.

**Mixed widths.** The narrowest number that differs between iterations
sets the lane count, and a wider one takes several registers: in a loop
over bytes with `f32` temporaries each float is four registers, and every
float operation four instructions. That is right for a body that mostly
moves bytes and wrong for one that mostly computes in floats, which is
better off with its input converted to `f32` by an earlier loop.

**Statements that run lane by lane.** The report names them. The usual one
is a call of a function with several results (`let a, b = f(x);`); two
functions of one result each are lowered.

**Short arms and long arms.** Both arms of a short `if` are computed for
every lane, which is the fast form when lanes disagree often. A long arm
is skipped when no lane needs it, at the price of a branch, which is the
fast form when whole registers agree. The compiler picks by the arm's
cost. Where a long arm is taken by one lane in every register, all lanes
pay for it; moving the rare case to a second pass over the elements that
need it is the remedy.

And what a `simd for` does not need: the loop does not have to be
"vectorizable" in the sense C programmers know. Data-dependent loops,
early `continue`s, nested `if`s with stores in them and function calls are
all lowered.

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

The widest the CPU has. A function with a `simd for` in it is compiled
once per instruction set, for SSE2, AVX2 and AVX-512 on x86-64, and every
call of the function runs the widest version the CPU supports. The rest of
the program is compiled for SSE2, so it runs on every x86-64 CPU. Nothing
has to be asked for.

The function in question is the one the loop's code ends up in. Where the
compiler inlines a small function with a `simd for` into its caller, the
caller has the versions. The body of a `par for` is a function of its own
here, so a `simd for` nested in a `par for` runs at full width on every
thread. Choosing a version is one test per call of the function, which a
loop does not notice. A [`simd fn`](reference.md#17-functions) asks for
the same versions for a function without a `simd for`, whose plain loops
the C compiler vectorizes.

What this costs is code size: such a function is in the program three
times. Where the machines a program will run on are known, `--simd` on
`goose build` gives the choice up for a smaller program:

| Option | The program is compiled for | Versions | It runs on |
|---|---|---|---|
| none (`--simd sse2+`) | SSE2 | AVX2 and AVX-512, picked at run time | every x86-64 CPU |
| `--simd avx2+` | AVX2 | AVX-512, picked at run time | CPUs with AVX2 |
| `--simd avx2` | AVX2 | none | CPUs with AVX2 |
| `--simd avx512` | AVX-512 | none | CPUs with AVX-512 |
| `--simd native` | the widest this machine has | none | this machine and ones like it |
| `--simd sse2` | SSE2 | none | every x86-64 CPU |

A level above SSE2 goes to the C compiler too (`/arch:AVX2`, `-mavx2`), so
all of the program is compiled for it, not the marked loops alone, and the
program stops at startup with a message on a CPU that lacks it. On arm64
there is the one instruction set, NEON, and the option changes nothing.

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

How to read it:

* **AVX2 is where it starts to pay**, and AVX-512 pays again: 1.2 to 4.5
  times at eight lanes and up to 7 at sixteen, on bodies the C compiler
  leaves scalar.
* **At SSE2 the gain is small, and a branchy body can lose.** Four lanes,
  with selects and lookups done the long way, are not much ahead of a
  good scalar loop with a branch predictor. This is why the versions are
  there without being asked for, and why `--simd sse2` is for a small
  program and not a fast one.
* **Straight-line code gains nothing**, because the C compiler vectorizes
  such a loop itself. Nothing is lost either.
* **A lowered loop never reaches the lane count.** Loads, stores and
  lanes that wait take their share.
* **The C compilers differ.** MSVC's lowered loops are level with clang's
  on most of these and well behind on volume, noise and particles; on
  particles they are slower than its own plain loop. gcc is within a
  fifth of clang on most. The same kernels written for ISPC, a
  compiler built for this model alone, run at about the speed clang gives
  here: at AVX2, Goose is level with it or ahead on seven of ten.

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

**What it costs.** Handing a loop to the pool takes a few microseconds
when the pool's threads are awake, and up to a millisecond when the
machine is busy and one of them has to be scheduled first. A loop with
less than about a millisecond of work on one thread therefore comes out
slower under `par for`, sometimes much slower. The frame's worth of
pixels, the scan over a million rows and the simulation step are `par`
loops; the row, the inner loop and the loop of a few thousand additions
are `simd` or plain.

**What it gains.** A loop that computes gains about the number of cores.
A loop that mostly moves memory, a copy or a sum over a large array, is
limited by memory bandwidth and may gain little from more threads.

**The pool.** It is created at the first `par for` that runs, with one
thread per logical CPU less one, and less one more for every sixteen (29
on a machine of 32), since a pool that takes every CPU gets preempted by
everything else the machine does. `GOOSE_THREADS=n` in the environment
sets the number, the calling thread included. `GOOSE_THREADS=1` runs every
`par for` in place, which is how to confirm that a program's output does
not depend on the threads; it never should.

**Nesting.** A `par for` reached from inside another one's body, directly
or through a call, runs its iterations on the thread it is on. A function
with a `par for` in it can be called from anywhere, and only the outermost
loop forks.

**Iterations are whole.** The body of a `par for` is ordinary code, run
by one thread per run of iterations. It may hold any loop and call
functions, recursive ones and `simd fn`s included, as long as they keep
to fixed-size locals and have no effects, as the body itself must
([section 2](#2-what-a-body-may-do)).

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

`par simd for` asks for both: runs on threads, and lanes within each run.
It is the short way to write an element-wise loop over a large array,
such as `par simd for &y, i in ys { y = a * xs[i] + y; }`. The run a
thread takes is lowered as a `simd for` is, its `if`s and inner loops
included, and `--simd-report` says so in the same words. Over a million
elements, with an inner `while` of up to 256 steps for each, the best of
several runs on 32 logical CPUs:

| | clang | MSVC |
|---|---|---|
| `simd for` | 32.9 ms | 42.9 ms |
| `par simd for` | 2.5 ms | 3.2 ms |
| `par for` over 64 chunks, a `simd for` in each | 2.3 ms | 3.8 ms |

Nest the two loops yourself where an iteration of the outer one is a unit
of its own, a row of an image or a block with scratch space, as in
[Mandelbrot](#71-a-loop-inside-the-body-mandelbrot) below. A `par simd
for` with a reduction is left to the C compiler for its lanes, as [any
loop with one](#when-a-loop-is-not-lowered) is.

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

A 60 by 16 image is far too little work for `par`; the structure is what
a real image wants, and at 1021 by 768 it is the last row of the table in
[section 5](#which-of-them-a-loop-gets).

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

`blur` in [section 2](#two-arrays): each output element from three input
elements, with `distinct` to say that the two arrays are two. This is
straight-line code, which a C compiler vectorizes from the plain loop too
once it knows what `distinct` and `simd` tell it. For an image, the same
loop runs per row, with the rows above and below as two more read-only
slices.

### 7.6 A loop over shared data: rays against spheres

Every iteration walks the same small array. The spheres are the same for
all lanes, so reading one is an ordinary load and the inner `for` is an
ordinary loop around vector code; only the ray, the distances and the
`if`s differ per lane. The `continue` takes the lanes that miss out of
the rest of that pass.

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

`wave_libm` calls C's `sin` once per element, and the report says so.
`wave` calls a sine written in Goose, which is inlined into the loop and
computed for all lanes at once: a `floor`, two selects and a polynomial.
It is also the same function on every platform, where C libraries differ
in the last digit.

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

Reductions, in all their forms: a float sum and two extremes as
`reduce var`, and an integer count as a plain `var`. The mean is the same
on every machine and at every thread count, and is not bit for bit what a
plain loop over the thousand values would give.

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

Loops with reductions are not yet lowered by the compiler itself
([section 9](#9-what-is-not-there-yet)); the C compiler vectorizes the
simple ones.

### 7.9 A histogram by partition

The program at the top of [section 6](#6-par-for-threads). Writes that
can collide, two elements in one bin, are made per partition into
counters the partition owns, and combined after the loop.

### 7.10 A loop that is not independent: a running sum

Every element of a running sum needs the one before it, so the loop
cannot be marked. Three loops that can be do the same work: sum each
partition, run over the `P` sums to find where each partition starts,
and let each partition add up its own elements from there.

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

Many "sequential" loops come apart this way: a pass that computes
something small per partition, a short sequential step over the
partitions, and a pass that uses it.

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

* Write the plain loop first and get it right. Then add the qualifier.
* Bind what you write: `for &x in xs`, or `a[i]` at the loop's own index,
  or a chunk. Mark the written parameter `distinct` when you read another
  one of its element type at other indices.
* Run `goose check --simd-report` and read every line that is not
  `lowered`.
* Keep the numbers of a hot body one width: `f32` with `i32`, `f64` with
  `i64`. Write `as i32` where a float becomes an index or a counter.
* Keep C's math functions out of hot bodies.
* `par` only around a millisecond of work or more; `simd` anywhere.
* For a large array: `par for` over partitions or rows, with a `simd for`
  inside.
* For a machine you know, `goose build --simd native`, or the level by
  name: no versions, the smallest program.
* Run with `GOOSE_THREADS=1`, and under `goose run`, when a result looks
  wrong: the loop is then the plain loop, and prints the same bytes.

---

## 9. What is not there yet

The feature is new, and some of what it will do is not built. None of the
following changes what a program computes; each is speed left on the
table today.

* **Reductions in lanes.** A loop with a reduction is not lowered by the
  compiler itself yet ([section 3](#when-a-loop-is-not-lowered)). The C
  compiler vectorizes the straight-line ones; a branchy body with a sum
  in it runs scalar.
  Until then, such a body can write a per-element result in a lowered
  loop and add it up in a second, plain one.
* **Fast `sin`, `exp`, `log` and `pow` in lanes.** They are C's, per lane
  ([section 4](#4-what-is-fast)).
* **Scatters.** A write at a computed index is not the iteration's, in
  either kind of loop, and that is by design: it is what makes a marked
  loop safe. Partitions cover the cases met so far.
* **MSVC on arm64, and `goose run`,** run the plain loop.
* **A few constructs** keep a loop from being lowered: a `match` with a
  jump in an arm on a value that differs between iterations, a slice that
  differs between iterations, a loop variable of an index type, a `defer`.

For readers who know ISPC: this is that model, with three differences.
Which values are `uniform` and which `varying` is inferred, not declared.
The independence of the iterations is checked, where a `foreach` that
races is the programmer's bug. And the loop has no meaning beyond the
plain loop's: there is no `programIndex`, no lane-level operation in the
source, and no fast-math, so the results are the scalar loop's bits.

---

## 10. What it costs to build

The three costs below apply to native builds with SIMD lanes. Neither
`goose check` nor `goose run` builds those lanes. For programs with
`par` loops or float reductions, `goose check` also analyzes stack use
after optimization to ensure that each loop body can run on a worker.

* **Code size.** A function with a `simd for` is in the executable once
  per instruction set. The Mandelbrot program above is 6 KB larger for it
  (189 KB against 183, under MSVC). A program whose marked loops are large
  grows by more: the volume renderer of `bench/spmd` is 290 KB by default
  and 215 KB built with `--simd avx512`, which leaves one copy.
* **C compile time.** A lowered loop is vector code several times the size
  of its scalar loop, compiled once per version. clang and gcc hardly
  notice. MSVC does: that renderer takes it 6.1 s to build by default,
  2.5 s with `--simd avx512`, and 0.9 s with its loops left scalar. Most
  loops are far smaller, and Mandelbrot builds in 0.56 s against 0.47.
* **The lane operations.** MSVC's C has no vector types, and gcc's are
  slow at part of what lanes need, so for those two the operations are x86
  intrinsics: a generated header of 2.5 MB that is part of the compiler,
  where clang needs a few hundred lines of macros. A program gets none of
  it unless it has a lowered `simd for`, and then only the sections for the
  lane widths its loops use: about 0.6 MB of C for loops over 32-bit
  values, which adds a tenth of a second to MSVC's compile by default and
  15 ms where `--simd` names one level, and of which the executable holds
  only what the loops call. Under clang the preprocessor skips it.
