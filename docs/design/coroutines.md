# Coroutines: what may be added to `coro fn`

<details>
<summary>Table of contents</summary>

- [1. What Goose has today](#1-what-goose-has-today)
  - [1.1 In short](#11-in-short)
  - [1.2 What later work has to keep](#12-what-later-work-has-to-keep)
  - [1.3 What a resume costs](#13-what-a-resume-costs)
- [2. Judging a frame by its header](#2-judging-a-frame-by-its-header)
- [3. The small surface: `resume`, `result` and declarations](#3-the-small-surface-resume-result-and-declarations)
  - [3.1 What the first resume passes](#31-what-the-first-resume-passes)
  - [3.2 Asking whether a frame has finished](#32-asking-whether-a-frame-has-finished)
  - [3.3 Which line an abort names](#33-which-line-an-abort-names)
  - [3.4 The `resume X` clause and `as`](#34-the-resume-x-clause-and-as)
  - [3.5 Parameters as fields](#35-parameters-as-fields)
  - [3.6 Declarations and calls that are refused](#36-declarations-and-calls-that-are-refused)
- [4. Yielding in a block](#4-yielding-in-a-block)
  - [4.1 What it is for](#41-what-it-is-for)
  - [4.2 What it would mean](#42-what-it-would-mean)
  - [4.3 What stands in the way](#43-what-stands-in-the-way)
  - [4.4 Coroutines and function values](#44-coroutines-and-function-values)
  - [4.5 `return` in a block, and `return … from`](#45-return-in-a-block-and-return--from)
- [5. A yield inside a larger expression](#5-a-yield-inside-a-larger-expression)
- [6. Smaller frames and faster resumes](#6-smaller-frames-and-faster-resumes)
  - [6.1 Storing and loading less](#61-storing-and-loading-less)
  - [6.2 Slots that share storage](#62-slots-that-share-storage)
  - [6.3 Large locals](#63-large-locals)
  - [6.4 Splicing called coroutines](#64-splicing-called-coroutines)
  - [6.5 Showing what a frame holds](#65-showing-what-a-frame-holds)
- [7. References into the frame's own locals](#7-references-into-the-frames-own-locals)
- [8. Cleanup across a yield](#8-cleanup-across-a-yield)
- [9. `for` over a generator](#9-for-over-a-generator)
- [10. The library on top](#10-the-library-on-top)
  - [10.1 The workload](#101-the-workload)
  - [10.2 Sockets and a readiness poll](#102-sockets-and-a-readiness-poll)
  - [10.3 A shared wait and event type](#103-a-shared-wait-and-event-type)
  - [10.4 A reference loop, and what is built on it](#104-a-reference-loop-and-what-is-built-on-it)
  - [10.5 Measuring a server](#105-measuring-a-server)
- [11. Tasks with data stacks of their own](#11-tasks-with-data-stacks-of-their-own)
- [12. Results of a size that is not fixed](#12-results-of-a-size-that-is-not-fixed)
- [13. Order](#13-order)
- [14. Open questions](#14-open-questions)
- [15. Considered and not chosen](#15-considered-and-not-chosen)
  - [15.1 Alternatives to the design](#151-alternatives-to-the-design)
  - [15.2 What came from elsewhere](#152-what-came-from-elsewhere)
- [References](#references)

</details>

Goose has stackless coroutines. A `coro fn` declares a function whose body
can suspend at a `yield`, and a struct type of the same name, its *frame*,
which holds what the body needs to continue. The rules are in
[spec §7.16](../goose_spec.md#716-coro-fn-coroutines-experimental), an
introduction is in the [reference](../reference.md#coroutines), and how the
compiler builds them is in
[implementation.md §3.17](../implementation.md#317-coroutines). The feature is
marked experimental: its rules may still change. This document is about what
is open: a change to the rules that would make frames simpler to judge, the
restrictions that could be lifted, the cost of a resume, and the library
that a server on coroutines needs.

## 1. What Goose has today

### 1.1 In short

* **A frame is a plain value.** `serve { c }` makes a frame and runs nothing.
  The frame has a fixed size, and lives where the program puts it: in a
  variable, a field, an array, a pool. It is copied, compared and stored as
  a struct is, and where it is flat it can be sent to another thread. No code
  runs when one is dropped.
* **One builtin drives it.** `resume(f, x)` runs the body to its next `yield`
  or to its end, and gives the yielded value and whether the body yielded.
  `result(f)` reads what a finished body returned.
* **Both directions carry typed data.** The value of a `yield` tells the
  resumer what the coroutine waits for, and the value of the `yield`
  expression is what the resumer passes back. `yield w as (Ready, Hangup)`
  names the answers that this wait takes.
* **A coroutine calls a coroutine** as a function is called. The callee's
  frame is part of the caller's, and its yields are the caller's.
* **At a yield**, no local whose size is not fixed is in scope, no `defer` is
  pending, no linear value is held, and nothing that is kept refers to the
  coroutine's own locals.
* **The rest is the library's**: event loops, timers, channels, cancellation.

[34_coro_patrol](../../samples/34_coro_patrol.goose) is a script that runs
across the frames of a game, and
[35_coro_server](../../samples/35_coro_server.goose) a line server with one
frame per connection, on a network that the sample simulates.
`test/coroutines/` holds the fixtures, `test/errors_tc/coro_*.goose` and
`test/errors/coro_*.goose` one rejection per rule.

### 1.2 What later work has to keep

* **Stackless.** The locals of a Goose function are on the native stack or on
  data stacks, and a suspended function can keep neither. The resumer's
  callees reuse the native stack, and the data stacks are assigned statically
  per specialization
  ([§10.3](../goose_spec.md#103-stack-assignment-deterministic-recipe)), so two
  suspended frames of one coroutine would need the same one. What a suspended
  coroutine owns is therefore a fixed-size value. This is the reason behind
  the rule for recursion as well
  ([§7.8](../goose_spec.md#78-recursion)): no nonfixed local is in scope at a
  call back into the cycle, since each activation would need a stack of its
  own. The advice is the same for both: own growable data outside, and pass it
  in by reference or as a link.
* **A frame is an ordinary value.** It can be dropped and copied, so nothing
  that must happen exactly once may depend on it, and no reference into it
  may be kept in it.
* **A resume is a call.** It is resolved at compile time, checked per call
  site as a specialization with the roots of that frame, and compiled to a
  direct call. Goose has no function pointers
  ([§7.6](../goose_spec.md#76-static-function-values)), so a coroutine cannot
  hand anyone a callback. It says what it waits for, as a value, and whoever
  resumed it resumes it again.
* **Between two yields, what is kept is in C locals.** A yield stores them in
  the frame and a resume loads them back. This is required, not a choice of
  code generation: bounds-check elimination and narrowing hold facts about
  locals, and a slot of a frame is storage that the frame's owner can
  overwrite while the body runs. A local that was read from the frame in
  place could not carry those facts.
* **A thread shares nothing**
  ([§11.2](../goose_spec.md#112-concurrency)). Coroutines run on the thread that
  resumes them, and a worker's globals are its own, so an event loop whose
  pools are globals is one loop per worker without further rules.
* **Code that uses no coroutine pays nothing**: no runtime state, no hidden
  parameter, no change to how a function is compiled or called.

### 1.3 What a resume costs

`bench/coro/resume_cost.goose` resumes 1024 frames in
turn, 40,000 times each. With clang 22 at `-O2` on x86-64 Windows:

| | ns per resume |
|---|---|
| a coroutine with five locals kept across its yield | 2.5 |
| the same script as a state machine written by hand, its fields updated in place | 1.4 |
| the script split over three coroutines that call each other | 2.6 |

Calling coroutines from coroutines is free here, because the C compiler
inlines the resume functions into each other. What a coroutine costs over
the state machine is the copying of every kept local at every yield: six
stores, six loads, three loads of parameters, and the tag, which is about
five cycles. Section 6 is about that difference.

## 2. Judging a frame by its header

Wherever a frame type is used, the checker needs facts about it: whether it
is flat, whether it holds references or index types, what else it contains.
These facts depend on the locals that the body keeps across its yields, and
those are known only once the body has been checked. So the compiler checks
the body on its own where the type is first needed, which can be inside a
global's declaration, a struct's validation, or another function's body. This
*layout check* runs as a root of its own, takes every typed global as
initialized, and keeps the specializations it makes apart from the
program's. It is the part of coroutines that fits the compiler least, and it
shows in the language:

* Every coroutine's body is checked at least twice.
* A body that names a global declared after the first use of the frame type
  is an error where that global's declaration writes no type. Even
  `const W = 70;` is refused there, so whether a program is accepted can
  depend on the order of its imports
  ([issue 524](https://github.com/aardappel/goose/issues/524)).
* What a frame can be used for cannot be read from the header:

```goose
var a: i64[>..] = [1, 2, 3];

coro fn pick(n: i64) yield i64 {
    let i = n as (u32 in a);
    yield 1;
    print(a[i]);
}
```

This coroutine takes one integer, but its frame cannot be sent to another
thread, because `i` is an index into this thread's `a`.

If every fact that the checker asks of a frame type followed from the header
(the parameters, the yield and resume types, the results), the kept locals
would matter to code generation alone. The layout could be whatever the first
ordinary check of the body finds, and the layout check would go, with its
special cases.

That takes one stronger rule: a reference or slice that is kept across a
yield leads from a *parameter*. Today it may also lead to a global or to
static data that the header does not mention. Under the stronger rule, a body
that keeps `let s = "abc";` or `let c .= conns.items[i];` across a yield would
have to take the string or the connection as a parameter, or find it again
after the yield.

It also takes an answer for locals of an index type, as in the example. They
are not references, no parameter leads to them, and a frame that holds one
may not cross threads. That answer has not been worked out.

This is a change to the rules, so it is cheaper before many programs exist
than after. What it would refuse can be measured beforehand, on the fixtures
and samples and on whatever coroutine code the packages have by then. The
test that it works is that issue 524's program compiles in either order, with
the layout check gone from `typecheck_coro.h`.

## 3. The small surface: `resume`, `result` and declarations

### 3.1 What the first resume passes

`resume(f, x)` on a new frame starts the body, and `x` is never seen, though
the checker demands it, and checks a literal variant against the `as` lists
of the yields. Every loop over frames has to pass something at that point;
the sample server passes the answer to a wait that the task does not have.
There are two ways out:

* the first resume takes no value, which makes starting a frame an operation
  of its own (a `start` beside `resume`);
* the body can read the value.

The first says what happens, and costs a second builtin and a second place
in the loop. The second keeps one path through the loop, and needs a way to
name the value in the body.

### 3.2 Asking whether a frame has finished

Resuming a finished frame aborts, and nothing tells beforehand. A loop over a
pool of frames keeps a flag beside each (`Task.live` in the sample server),
although the frame's tag has the answer. Either of these would do:

* a `done(f)` builtin that compares the tag;
* a `resume` that keeps returning `false` for a finished frame, with the zero
  value of the yield type, as the resume that finished it did.

The second would also leave nothing in a `resume` that can abort, for a
coroutine whose yields have no `as` lists. Today every `resume` counts as an
operation that may abort, whose check no proof removes, so an
[`abortfree fn`](../goose_spec.md#719-abortfree-fn-nothing-left-that-can-abort)
cannot contain one. What it gives up is the abort that catches a scheduler
which has lost track of its tasks.

### 3.3 Which line an abort names

The abort for a finished frame names the line of the `coro fn`, and the abort
for an answer that a yield does not take names the line of the yield. In both
cases the programmer needs the line of the `resume` that did it, and in the
second case both lines. The checks are in the resume function, which does not
know where it was called from. The standard library's functions solve the same
problem with a hidden argument that says where the program called them
([implementation.md §6.4](../implementation.md#64-the-calling-convention-c3),
`gs_at`; [call_location.md](call_location.md)). A resume function could take
one too, or the check for a finished frame could be made at the call. Either
adds to every resume that the C compiler does not inline, so it should be
measured with `resume_cost.goose`.

### 3.4 The `resume X` clause and `as`

Two parts of the syntax are not settled:

* **How the resume type is declared.** `resume X` in the header is one way. A
  marked parameter (`ev: resume Event`) is another. The clause could also be
  dropped, with a `var` parameter in its place that the resumer writes before
  each resume. The value is kept as part of `resume` because cancellation
  and the byte counts of completed I/O are naturally answers, and because a
  value in a register is cheaper than a store and a load through the frame.
* **How a yield lists its answers.** `yield e as V` borrows `as` from the
  checked conversion, since it is one: the resume's value converted to a
  narrower type. But it takes the place of an ordinary cast of `e`, so
  `yield n as i32` is an error whose message says to write
  `yield (n as i32)`. `yield e expect V` and `yield e -> (V1, V2)` would not
  collide.

The lists could also be written once, on the variants of the type that the
coroutine yields:

```goose
// Not Goose today: each wait names the answers it takes.
enum Wait {
    Readable { fd: i64 } -> Ready, Hangup, Cancel,
    Timer { deadline_ns: i64 } -> Timeout, Cancel,
}
```

Every yield of that variant would then be narrowed alike, with the same check
in the resume, and the protocol would be documented in one place. The cost is
syntax on enums that only coroutines use. This is worth taking up if lists at
each yield turn out too scattered to document a protocol.

### 3.5 Parameters as fields

The parameters of a coroutine are fields of its frame that anyone may read,
and follow the rules for fields:

* A slice parameter that is to accept read-only data has to be declared
  `const`, where a function's would be instantiated either way
  ([§9.5](../goose_spec.md#95-writability)).
* A `var` parameter is shared with the frame's owner, so the body reads it
  back at every resume, and no narrowing of it holds across a yield.

Visible fields are convenient: a loop reads which connection a frame serves
from the frame itself. The alternative is a frame that offers `resume` and
`result` and nothing else, which would be tidier and would leave the compiler
free to drop a parameter that the rest of the body does not need. Neither
matters to speed today.

### 3.6 Declarations and calls that are refused

Each of these is an error today that no rule of the language requires:

* a call of a coroutine that has several results
  (`let a, b = worker(1);`), which is refused even where only the first is
  wanted; a coroutine that is started and resumed can have them;
* overloads of a `coro fn`, which would each need a frame type of the same
  name;
* a `coro fn` declared inside a function.

A `coro fn` cannot be a `thread_fn` or a `simd fn` either, for which no use has
been found.

## 4. Yielding in a block

### 4.1 What it is for

A block that is passed to a function cannot yield. This is the largest
missing piece, because it is how one would naturally write a generator over
a container:

```goose
// An error today: the block that is passed to each_rev yields.
coro fn backwards(xs: const i64[:]) yield i64 {
    each_rev(xs) { yield it; };
}
```

The loop has to be written out in the coroutine instead:

```goose
coro fn backwards(xs: const i64[:]) yield i64 {
    var i = xs.len;
    while i > 0 {
        i -= 1;
        yield xs[i];
    }
}
```

For `each_rev` that is a small loss. It is a larger one for `each_word` or
`each_utf8`, for the walk of a tree, and for anything a program wrote as a
function with a block. In most languages this is where a second version of
the library appears, one for ordinary code and one for coroutines. Goose need
not have that split. A function value is a compile-time entity, and the
function that takes it is specialized for it
([§7.6](../goose_spec.md#76-static-function-values)). So `each_rev` with a
block that yields is, in that specialization, code that yields, and `each_rev`
itself needs no change and no mark. Kotlin gets the same from `inline fun`.

### 4.2 What it would mean

The function that takes the block becomes, in that specialization, part of the
coroutine. Its own locals are then subject to the rules at a yield as the
coroutine's are:

* What it keeps across the block's yield joins the frame. For `each_rev` that
  is the loop index.
* No local of it that is in scope at the yield has a size that is not fixed,
  and its result has a fixed size. The destination of a nonfixed result is in
  use from the call until the value arrives, which would be in a later
  resume. So a block that yields can be passed to `each_rev`, `each_chunk`,
  `each_split`, `any` or `fold`, but not to `map` or `filter`, and not to
  `exception::try`, whose `handler` returns an `E[]`. A `try` that keeps the
  error in a fixed-size slot would be a small addition to the library.
* The yield must not interrupt a larger expression of the function
  (section 5): `if F(x) { … }` and `a = F(a, x);` are fine,
  `out.push(F(x))` is not.
* A block passed into a recursive cycle cannot yield.
* A reference that the function keeps may not lead to the coroutine's own
  locals. A slice of a local array passed to `each_rev` is such a reference,
  so `let xs = [1, 2, 3]; each_rev(xs) { yield it; };` would still be an error
  without section 7.

### 4.3 What stands in the way

The checker knows which specialization the block is spliced into, so it can
apply the rules above there. The work is in the frame and the code. The
function that takes the block is compiled as a C function of its own, which
holds its locals, and the block in it reads and writes the locals of the
coroutine around it. When the block yields, both have to be stored, and a
resume has to get back to the middle of both. There are two forms:

* The specialization is treated as a called coroutine is, with a nested frame
  and a tag of its own. Its block then changes the coroutine's locals while
  those are C locals of another C function, so they have to be stored before
  the call and loaded after it, or be reached through the frame.
* The specialization is spliced into the coroutine's resume function, so that
  there is one tag and one set of C locals. Called coroutines are not spliced
  today either (section 6.4), so this form would be new.

Which one fits is the first thing to find out. The errors to look for are
the kind that the existing implementation had: something that code
generation caches across statements, and that was not known to end at a
yield. The debug build that overwrites the C stack before each resume
(implementation.md §3.17) finds those, so every fixture for this should run in
one.

### 4.4 Coroutines and function values

Two related forms are refused as well.

**A coroutine that takes a function value.**

```goose
// Can be declared today, but not called with a block or a function.
coro fn wait_until<F>() {
    while !F() { yield Wait.Any; }
}
```

Such a coroutine could be called from another, as
`wait_until() { ready(c) };`. It could not be started, since a literal has
nothing to bind `F` to.

**A coroutine as a function value.** This is what would let a library's
coroutine commit to no protocol. A function that waits through a function value,

```goose
// Not possible today where Sleep is a coroutine.
fn tick<Sleep, Work>(period_ns: i64) {
    loop { Sleep(period_ns); Work(); }
}
```

is an ordinary function that names no `Wait` and no `Event`. A program would
pass its own `coro fn` as `Sleep`, which yields in the program's own protocol,
and the specialization would join the calling coroutine as it does for a
block. Neither an adapter nor a merged enum is written. Zig's second design
for asynchronous I/O reaches the same independence by passing an interface
value to every function that waits ([Cro][zig-io]), at the cost of an indirect
call that a function value does not have. Section 10.3 has the other way for
libraries to agree, a shared type.

### 4.5 `return` in a block, and `return … from`

A `return` in a block returns from the named function around it
([§7.6](../goose_spec.md#76-static-function-values)), so in a coroutine it
would finish the frame. That is not supported, whether the block yields or
not. In code generation it is a long-distance return whose target is the
resume function, which would also have to store the results and set the tag.

`return e from g` where `g` is a coroutine is not supported either. What it
should mean is clear where the target is on the path from the `resume` to the
body: the coroutine itself, or one that called it, since a called coroutine
runs only through its caller's resume. A target outside, such as the function
that made the frame or the one that resumes it, stays an error, because the
body is not checked as called from there
([§7.9](../goose_spec.md#79-return--from-long-distance-return)). Leaving a
*callee* of the coroutine this way works today, with or without yields in the
rest of the body, so `exception::try` can be used between two yields.

## 5. A yield inside a larger expression

A yield stands only where nothing that the statement has evaluated waits for
it: as a statement, the value of a `let`, the condition of an `if`, the left
operand of an operator. `f(a, yield b)` and `n + (yield w)` are errors, and
so is a yield as the value of an assignment to anything but a local.
Accepting them means storing the operands that were already evaluated in
the frame, as compiler temporaries. They always have a fixed size, because the
rule against nonfixed temporaries applies first.

In practice the restriction costs a `let` now and then, and the error message
says so. It matters more for blocks (section 4.2), where the expression
around the call of the block is in someone else's function, and a `let`
cannot be added. If blocks are built, `out.push(F(x))` in a fixed-capacity
array is the case to look at.

The same restriction applies to a `for` loop that yields, which walks a
sequence that is named by a path or a range evaluated before the loop. A
`for` over a call's result would keep that result in the frame.

## 6. Smaller frames and faster resumes

A frame holds the parameters, the results, a tag, and a slot for every local
that is named after a yield in its scope. Every yield stores all the locals
kept at that point, and the resume loads them back.

### 6.1 Storing and loading less

Two refinements would recover most of the difference in section 1.3:

* store only the locals that were assigned since they were loaded;
* load only the locals that are read before the next yield.

Both are liveness questions within one resume function, and change no rule.
The second needs the first: a local that was not loaded must not be stored.
`resume_cost.goose` measures the result directly, and its hand-written state
machine is the target.

### 6.2 Slots that share storage

Two locals that are never kept at the same yield could share a slot. The frame
would then be as large as the largest set of locals that is live across one
yield, instead of the sum of all. Rust's compiler lays its futures out this
way, after the sum had made the sizes of nested futures grow exponentially
([Mandry][mandry]). A called coroutine's frame is a kept local like any other
here, so a coroutine that calls several others one after the other would gain
the most.

Comparing frames with `==` and writing them with `to_bytes` go over all slots.
With shared slots, what a slot holds depends on the tag, so both would have to
follow the tag, or be given up.

### 6.3 Large locals

A kept local that is a large array, such as a `u8[..1024]`, is copied out and
in at each yield, which is 2 KB of traffic per resume. A local above some size
could stay in the frame, and be read and written there in place. It would then
be storage that the frame's owner can overwrite, so no fact about it could
hold across anything that might reach the frame (section 1.2). The idiom today
is to own the buffer outside the coroutine and pass it in, which a server
wants anyway, so this waits for a program that shows the need.

### 6.4 Splicing called coroutines

A called coroutine has a tag of its own in a frame nested in the caller's, so
a resume of a coroutine three calls deep passes three switches. The callee's
code could instead be spliced into the caller's resume function, with its
yields numbered among the caller's: one tag and one switch, at the cost of a
copy of the callee's code per call site.

There is no case for this yet. A sketch of the feature from the community
([bitspittle][bitspittle]) measured hand-lowered patrols on an Apple M3 Pro at
0.88 ns per resume for a hand-written machine, 1.28 ns for nested tags and
0.97 ns for spliced code, with 22, 48 and 24 bytes of state. With Goose's own
implementation, three nested coroutines cost what one does (section 1.3),
because the C compiler merges the switches. What would reopen the question is
a measurement where the C compiler does not inline: callees too large for it,
or the in-process TinyCC backend. Splicing would also make frames smaller, by
a tag and its padding per level.

### 6.5 Showing what a frame holds

What a coroutine keeps, and so what a frame weighs, is not visible in the
source. A server with a million connections has to know it. Two places could
show it: a listing by the compiler of each frame's size and of the locals
that each yield keeps, and the editor's hover on a `coro fn`. The compiler has
the information once the layout is settled.

## 7. References into the frame's own locals

A reference or slice into one of the coroutine's own locals may not be kept
across a yield, since each resume loads the locals afresh into different
places:

```goose
coro fn t(n: i64) yield i64 {
    let buf = [n, n + 1, n + 2];
    let s = buf[1..];
    yield 0;
    yield s[0];             // error: s refers to buf, a local of the coroutine
}
```

The programmer keeps an index in place of the slice, or keeps `buf` outside.
This rule is what makes a frame an ordinary value. Rust allows the reference
instead, and needs `Pin` to say that a future no longer moves
([RFC 2349][rfc2349]).

The rule could be relaxed without giving that up. A local whose address
crosses a yield would live in the frame, in place, and a reference to it would
be stored as an offset within the frame. References to it are rooted at the
frame's storage. The frame stays copyable, because a copy of the whole region
moves the offset and its target together. This is
[TODO 16](../goose_spec.md#appendix-b-todo--open-items) of the spec, copying
values that hold self-relative references, and depends on it.

The costs are those of section 6.3 for such locals, plus that their slots
cannot be shared (section 6.2). It would also allow a block that yields over
a local array (section 4.2). The error message points at a fix that is
usually better, so this waits for programs that need it.

## 8. Cleanup across a yield

No `defer` may be pending at a yield, and no linear value may be held at one.
The first reason one thinks of, that the end of the block comes in a later
resume, is not the real one: a `defer` body names locals and things outside
the coroutine, and both are there in whichever resume reaches the end. The
real reason is that a suspended frame may be dropped, so that the end never
comes, or copied, so that it comes twice.

What a coroutine holds across a wait is therefore kept outside it, in a linear
field of a pool element that the loop releases. The fixture
`test/coroutines/coro_task_table.goose` shows the
pattern. The alternative is a frame that is itself linear: it can be neither
dropped nor copied, and a generated `cancel(f)` runs the pending `defer`
bodies. [ownership.md](ownership.md) (linear frames and `cancel`) works it out,
since the question is about linear values and not about yields.

Cooperative cancellation needs nothing further. It is a resume value, such as
an `Event.Cancel`, which the body sees at its yield and answers by returning.

## 9. `for` over a generator

A generator is consumed by hand today:

```goose
loop {
    let x, more = resume(g);
    guard more else { break; }
    print(x);
}
```

`for x in g { print(x); }` could stand for this. It would apply to a frame
without a resume type, since the loop has nothing to pass. Whether `g` may be
a literal, which the loop then owns, and what the loop does with the
coroutine's result, are to be decided with it.

A further step is a convention by which a container offers its elements as a
generator. For most containers a function with a block is simpler and
compiles to a plain loop, so section 4 comes first. A generator is what is
needed where two sequences are walked in step, or where the consumer stops
and continues later.

## 10. The library on top

### 10.1 The workload

The main use the feature was designed for is a server:

* A server has far more waits than threads: 10⁴ to 10⁶ connections, each
  mostly waiting for input, for a backend, for a timer, or for room to write.
* The kernel hands the program a batch of events. The program finds the
  connection that each event belongs to and runs it until it waits again.
  A coroutine helps to the extent that the logic of a connection can be
  written as straight-line code while this loop stays what it is.
* The work between two waits is often a few hundred instructions. An
  allocation, a lock or an indirect call per wait is measurable there. A
  switch and a few loads are not.
* Memory per connection decides the scale. A frame of tens of bytes beside a
  pooled buffer lets a million connections fit.
* The fastest servers run one loop per core and share nothing between cores
  ([Seastar][seastar], [glommio][glommio], [monoio][monoio]), with the kernel
  spreading connections over them. In Goose that is a `thread_fn` per core,
  each with its own copies of the globals.

`35_coro_server.goose` has this shape. What it lacks is a network.

### 10.2 Sockets and a readiness poll

A program that serves real connections needs nonblocking sockets and a way to
wait for many of them. This will be a package, or several, and not part of the
standard library ([stdlib_design.md](stdlib_design.md), networking), bound
through `extern fn`. In the order in which they are useful:

1. sockets and `poll`, which exist everywhere;
2. `epoll`, `kqueue` and IOCP;
3. `io_uring`, for a protocol based on completion.

With *readiness*, the kernel says that a socket can be read, and the
coroutine reads it. With *completion*, the program hands the kernel a buffer,
and the kernel says when it has been filled. The second needs a buffer that
stays valid while the task is suspended. That made it hard to fit into Rust,
whose futures borrow their buffers. In Goose the buffer belongs to an element
of a pool, so a coroutine can yield a slice of it and receive the byte count
as the answer:

```goose
// A sketch: the loop submits `into` to the kernel and answers with Done.
enum Wait {
    Read { fd: i64, into: u8[:] },
    Write { fd: i64, from: const u8[:] },
}
enum Event { Done { n: i64 }, Hangup, Cancel }

coro fn fill(c: Conn&<u32 in conns.items>) -> i64 resume Event {
    match yield (Wait.Read { fd: c.fd, into: c.inbuf[..] }) as (Done, Hangup) {
        Done d => { return d.n; },
        Hangup => { return 0; },
    }
}
```

### 10.3 A shared wait and event type

A coroutine from a library yields values of some type, and the loop that
resumes it has to understand them. In Rust any future runs on any executor,
because a future is given a `Waker`, which is a pointer and a table of
functions. Goose's protocol is plain data, which is cheaper, but ties a
library's coroutine to the enum it yields.

The simplest answer is one conventional pair of types, a `Wait` and an
`Event`, that libraries yield and accept and that a reference loop consumes.
A program with other needs defines its own and adapts. Since sockets come from
packages, the pair would have to be in a place that they all import, which the
standard library is. The language would stay indifferent to it.

The other answer is a library that names no protocol: its functions take what
they wait with as a function value (section 4.4). It needs that section, and
it suits small pieces, since every such function carries a type parameter for
each kind of wait.

Whichever it is, a library should keep the waiting apart from the protocol it
implements. A parser that takes bytes and says "need more" or "done" serves
blocking code and coroutines alike, and can be tested without a socket. The
Python community calls this [sans-I/O][sansio]. In the sample server,
`respond` is such a function, and only `read_line` and `write_all` are
coroutines.

### 10.4 A reference loop, and what is built on it

With sockets and the shared types, a library can offer an event loop: a table
from socket to frame, a heap of deadlines, a list of what is ready. The
following are all libraries over `resume`, and choices that a server, a game
and an embedded program make differently:

* **Timers**: a heap of deadlines that the loop looks at between events.
* **Channels** between coroutines of one thread: an array and a variant of
  the wait type. Between threads, the typed queues.
* **Waiting for one of several things**: a variant of the wait type that
  holds several reasons, or a coroutine that resumes two frames in turn.
* **Structured concurrency**: a function that owns a local array of frames
  and does not end until all have finished
  ([Smith][njs], [Elizarov][elizarov]). The outlives rule gives half of it: a
  frame cannot outlive what it refers to.
* **Cancellation**: which answer means stop, and who sends it.
* **Blocking**: a loop that satisfies the waits of one frame by blocking, for
  the use of a coroutine from ordinary code.
* **Work that blocks** (files, name lookup, a long computation) is sent to
  workers through queues, and the coroutine waits for the reply as it waits
  for a socket.

C++'s senders and receivers ([P2300][p2300]) are prior art for this layer: work
is described, connected to a receiver and started, without an allocation or
an indirect call.

### 10.5 Measuring a server

What a resume costs is known, but whether a server on coroutines is as fast as
one written by hand is not. The benchmark for it is an echo server over 10⁵
connections, each a pooled frame, in Goose and in three other forms: plain C
with `epoll`, Rust with tokio, and Go. It would show whether the cost per
event is the switch and the few loads that section 10.1 assumes. It needs
sockets, at least as `extern fn`s in the benchmark itself.

## 11. Tasks with data stacks of their own

No growable local may be in scope at a yield. A task that owned a block of data
stacks could keep its growable locals there, by switching to its own block at
each resume. Threads have such blocks already.

It cannot be the ordinary form. Every data stack reserves address space, 2 GB
by default, and one budget of 32 TB bounds them all
([§10.4](../goose_spec.md#104-runtime-environment)). A few thousand tasks would
be the most, and tens for a program with many stacks, where a server wants a
hundred thousand. As an option on the declaration, for a bounded number of
heavy tasks, it is possible. What the option looks like, how a program states
the number, and what a resume then costs are open. It would build on the
dynamic stacks of [§11.4](../goose_spec.md#114-dynamic-stacks-future), which are
future work as well.

## 12. Results of a size that is not fixed

What a coroutine yields and returns has a fixed size. A `u8[>..]` result is
built at its destination by the call that produces it
([§7.3](../goose_spec.md#73-return-values-and-result-placement)). For a
coroutine that would be one of many calls of `resume`, and the destination
would have to be reserved across all of them, during which the resumer could
not use that stack. The idiom is the one for recursion: append to a buffer
that is passed in by reference. This would be looked at again if real code
wants a `coro fn` that gives a growable array.

## 13. Order

1. Section 2 first, if it is wanted at all, because it changes which programs
   are accepted. The choices of sections 3.1, 3.2, 3.4 and 3.5 change programs
   too, and belong with it.
2. Yielding in a block (section 4), the largest gap in what can be written.
3. Storing and loading less (section 6.1) changes no program, has a benchmark
   and a target, and can be done at any time. So can the listing of
   section 6.5.
4. A socket package, then the shared types and the loop, then the server
   benchmark (section 10). These need nothing from the compiler.
5. The rest waits for programs that ask for it: slots that share storage,
   references into the frame, `for` over a generator, tasks with stacks,
   nonfixed results.

[ownership.md](ownership.md) (linear frames) has its own order, and depends on
nothing here except the choice in section 2: whether a frame is linear would
have to be read from its header too.

## 14. Open questions

* Whether locals of an index type can be kept across a yield if a frame is
  judged by its header (section 2).
* Whether the first resume should carry a value (section 3.1).
* Whether a finished frame should be asked, or keep answering `false`
  (section 3.2).
* Whether the parameters should be visible as fields (section 3.5).
* How a function that is passed a yielding block is compiled: a nested frame,
  or spliced into the coroutine (section 4.3).
* Where a shared `Wait` and `Event` would live, and which waits they name
  (section 10.3).

## 15. Considered and not chosen

### 15.1 Alternatives to the design

* **Stackful coroutines** (Go, Lua, Java's virtual threads). Any function
  could then suspend, at any depth. Each coroutine would need data stacks of
  its own, whose address space limits their number (section 11). Go keeps its
  stacks small by copying them when they grow ([contiguous stacks][go-stacks]),
  and Goose's references are raw addresses that nothing can rewrite. Switching
  stacks also takes assembly per platform, and WebAssembly has no way to do it
  yet ([proposal][wasm-switch]). Rust removed its green threads for similar
  reasons ([RFC 230][rfc230]).
* **Inferring which functions are coroutines**, as Zig's first design did
  ([0.10][zig010]). Whether a function suspended, and how large its frame was,
  then depended on its whole call tree without a mark in the source. The
  design was removed in [0.11][zig011]. Goose marks them.
* **A type expression for the frame**, such as `co<f>`, instead of a type
  named by the function. It would need a type that names a function, which
  nothing else in Goose has.
* **A state struct declared by the user**, where the compiler only checks that
  nothing else crosses a yield, as [Protothreads][protothreads] leave it to
  the programmer. This gives up the convenience that the feature exists for.
* **A bare suspension** without values, with the coroutine and its resumer
  communicating through the frame's fields. It is enough for a game that
  resumes every task at every tick. A server's loop has to learn what each of
  10⁵ tasks waits for without asking each one.
* **Running to the first yield when the frame is made**, as Kotlin does. A
  literal that runs nothing is simpler, and the owner decides when work
  happens.
* **Frames that hold references into themselves and are never copied or
  moved.** They could not be popped, sent or compared, and every local would
  live in the frame. Section 7 has a relaxation without those costs.
* **Frames on the heap, and callbacks to resume them** (C++'s coroutine
  handles, Rust's wakers, Kotlin's continuations). Each is an allocation or an
  indirect call per task or per wait.
* **Reading frames with `from_bytes`.** That the tag is in range does not
  establish what the body assumes of its slots at that tag, such as an index
  that was proven in range or an optional that was narrowed.
* **Declaring for each wait the one type that answers it**, with a resume that
  names the condition it fulfils
  ([goose-resume-conditions][conditions]). Which wait a frame is at is known
  only as the program runs, since a scheduler files frames and picks them up
  later, so the pairing is checked at run time in every design. A resume per
  condition then needs a branch per condition where a loop now has one
  `resume(f, x)`. And few waits have one kind of answer once cancellation,
  hangup and timeout are counted. The lists after `as` came out of this
  comparison: they type each yield, and the resume checks them. Two pull
  requests by its author
  ([367](https://github.com/aardappel/goose/pull/367),
  [469](https://github.com/aardappel/goose/pull/469)) prepared a form in which
  the waits are functions that the scheduler supplies, taken by name from the
  caller's scope or declared in a library for its importer to define. Both are
  closed.

### 15.2 What came from elsewhere

De Moura and Ierusalimschy ([Revisiting Coroutines][revisiting]) classify
coroutines by whether they can suspend from inside a nested ordinary call,
whether they transfer to any other or yield to whoever resumed them, and
whether they are values. Goose's are stackless, asymmetric, and values.

| What Goose does | Where it was learned |
|---|---|
| nothing runs until the first resume, called coroutines are nested in the caller's state, the size is static | Rust ([RFC 2394][rfc2394]) |
| the function names the frame's type, and the caller places the frame | Zig 0.10 |
| `resume` and `yield` pass one value each way | Lua ([manual][lua]) |
| a called coroutine's yields are the caller's | Python's `yield from` ([PEP 380][pep380]) |
| a small language feature, with everything else in libraries | Kotlin ([KEEP][keep]) |
| cancellation arrives at a yield, as a value | Kotlin and Python ([PEP 342][pep342]), where it is an exception |
| no reference into the frame's own locals, so no `Pin` | the experience with Rust's ([boats][boats-pin]) |
| a wait is data, and the loop knows which frame it holds | the cost of wakers and handles in Rust and C++ |
| one loop per thread, buffers in pools | Seastar, glommio, monoio |

Dropping a suspended task is safe for memory in Rust, but loses the progress
it had made, which its libraries document as
["cancellation safety"][tokio-cancel]. A Goose frame loses only itself:
growable data and connections are outside it by the rules at a yield.

## References

[revisiting]: https://www.inf.puc-rio.br/~roberto/docs/MCC15-04.pdf "de Moura, Ierusalimschy: Revisiting Coroutines, ACM TOPLAS 2009"
[rfc230]: https://rust-lang.github.io/rfcs/0230-remove-runtime.html "Rust RFC 230: remove the green-threading runtime (2014)"
[rfc2394]: https://rust-lang.github.io/rfcs/2394-async_await.html "Rust RFC 2394: async/await"
[rfc2349]: https://rust-lang.github.io/rfcs/2349-pin.html "Rust RFC 2349: Pin"
[mandry]: https://tmandry.gitlab.io/blog/posts/optimizing-await-1/ "Mandry: Optimizing await (generator layout)"
[boats-pin]: https://without.boats/blog/pin/ "boats: Pin"
[glommio]: https://www.datadoghq.com/blog/engineering/introducing-glommio/ "Introducing glommio: thread-per-core on io_uring"
[tokio-cancel]: https://docs.rs/tokio/latest/tokio/macro.select.html#cancellation-safety "tokio::select! cancellation safety"
[sansio]: https://sans-io.readthedocs.io/ "Writing I/O-free (sans-I/O) protocol implementations"
[p2300]: https://wg21.link/p2300 "P2300: std::execution (C++26)"
[keep]: https://github.com/Kotlin/KEEP/blob/master/proposals/coroutines.md "Kotlin KEEP: Coroutines"
[elizarov]: https://elizarov.medium.com/structured-concurrency-722d765aa952 "Elizarov: Structured concurrency"
[njs]: https://vorpus.org/blog/notes-on-structured-concurrency-or-go-statement-considered-harmful/ "Smith: Notes on structured concurrency"
[go-stacks]: https://docs.google.com/document/d/1wAaf1rYoM4S4gtnPh0zOlGzWtrZFQ5suE8qr2sD8aWQ "Go: contiguous stacks design"
[zig010]: https://ziglang.org/documentation/0.10.1/#Async-Functions "Zig 0.10.1: async functions and @Frame"
[zig011]: https://ziglang.org/download/0.11.0/release-notes.html "Zig 0.11.0 release notes"
[zig-io]: https://kristoff.it/blog/zig-new-async-io/ "Cro: Zig's new async I/O (2025)"
[pep342]: https://peps.python.org/pep-0342/ "PEP 342: coroutines via enhanced generators"
[pep380]: https://peps.python.org/pep-0380/ "PEP 380: yield from"
[lua]: https://www.lua.org/manual/5.4/manual.html#2.6 "Lua 5.4 manual: coroutines"
[protothreads]: http://dunkels.com/adam/pt/ "Dunkels: Protothreads"
[seastar]: https://seastar.io/ "Seastar"
[monoio]: https://github.com/bytedance/monoio "monoio"
[wasm-switch]: https://github.com/WebAssembly/stack-switching "WebAssembly stack-switching proposal"
[bitspittle]: https://github.com/bitspittle/goose/blob/suspend-fn-proposal/docs/design/suspend_fn.md "bitspittle: suspend_fn proposal"
[conditions]: https://github.com/bkietz/goose-resume-conditions "bkietz: Goose coroutines with resume conditions"
