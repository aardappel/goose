# Linear handles: what may be added to `linear`

<details>
<summary>Table of contents</summary>

- [1. What Goose has today](#1-what-goose-has-today)
  - [1.1 In short](#11-in-short)
  - [1.2 An obligation, not a release](#12-an-obligation-not-a-release)
  - [1.3 What it does not promise](#13-what-it-does-not-promise)
- [2. Closing a pool's bookkeeping](#2-closing-a-pools-bookkeeping)
- [3. Handles that name their pool](#3-handles-that-name-their-pool)
- [4. Pools that are locals](#4-pools-that-are-locals)
- [5. Coroutines that hold something across a wait](#5-coroutines-that-hold-something-across-a-wait)
  - [5.1 Why a frame holds no linear value](#51-why-a-frame-holds-no-linear-value)
  - [5.2 Linear frames and `cancel`](#52-linear-frames-and-cancel)
  - [5.3 The two forms side by side](#53-the-two-forms-side-by-side)
  - [5.4 What is not worked out](#54-what-is-not-worked-out)
  - [5.5 How it would be built and tested](#55-how-it-would-be-built-and-tested)
  - [5.6 Prior art](#56-prior-art)
- [6. Handles the compiler releases (affine values)](#6-handles-the-compiler-releases-affine-values)
  - [6.1 What the linear rules refuse](#61-what-the-linear-rules-refuse)
  - [6.2 The design](#62-the-design)
  - [6.3 What `defer` is still for](#63-what-defer-is-still-for)
- [7. Refusing references to a released slot](#7-refusing-references-to-a-released-slot)
- [8. Places a linear value cannot go](#8-places-a-linear-value-cannot-go)
  - [8.1 What is refused](#81-what-is-refused)
  - [8.2 Handles without an empty value](#82-handles-without-an-empty-value)
  - [8.3 Runs of handles, and trees](#83-runs-of-handles-and-trees)
  - [8.4 A handle from a plain reference](#84-a-handle-from-a-plain-reference)
  - [8.5 Dictionaries, and removing many elements](#85-dictionaries-and-removing-many-elements)
- [9. Handles outside the pools](#9-handles-outside-the-pools)
- [10. Order](#10-order)
- [11. Open questions](#11-open-questions)
- [12. Considered and not chosen](#12-considered-and-not-chosen)
- [References](#references)

</details>

A pool gives out slots, and nothing about a plain reference to one says that
it has to be given back. `linear` says it: a `linear T&` is an *obligation*
that the checker follows, and that every path through the program has to end
exactly once. The rules are in
[spec §5.5](../goose_spec.md#55-linear-handles-experimental), and the
[reference](../reference.md#linear-handles) shows them in use. The feature is
marked experimental, and the rules may change. This document is about what is
open: gaps in what `linear` guarantees, places it does not reach yet, and two
larger additions, coroutine frames that hold resources and handles that the
compiler releases.

## 1. What Goose has today

### 1.1 In short

* `linear` qualifies a type, as `const` does: `linear Node&` for a slot of a
  pool, `linear u8[:]` for a run, `linear Window` or `linear u64` for a handle
  from C. A value of such a type is not copied. It is *consumed* exactly once
  on every path: passed to a `linear` parameter, returned, stored where the
  type is linear, or bound to a variable whose declaration writes the type.
  Any other use borrows it as its plain type.
* A `defer` that consumes a variable *claims* it, for every exit of its block.
* The pools in the standard library have linear operations beside their plain
  ones: `take` and `release` on a [slot_pool](../stdlib.md#slot_pool),
  `take_slice`, `take_copy`, `resize` and `release` on a
  [slice_pool](../stdlib.md#slice_pool).
* A field can be linear where its type has an empty value (`linear T?`,
  `linear T[:]`). `take(place)` empties it and `replace(place, v)` exchanges
  what it holds. Where the element of a pool has such fields, `release` takes
  a block that has to empty each of them, and a forgotten field is a compile
  error.
* A growable array can hold linear values. They enter by `push` and leave by
  `pop`, and a local one has to be empty where its scope ends, which is
  checked as the program runs.
* `trusted fn` marks the functions where an obligation begins or ends
  unchecked. The pools' operations are such functions.

[33_linear_handles](../../samples/33_linear_handles.goose) is a table of
connections whose buffers cannot leak. The fixtures are
`test/errors_tc/linear_*.goose` and `linear_*` under the other directories of
`test/`.

### 1.2 An obligation, not a release

Ownership in Rust or C++ is two things in one. A value is not copied and not
used after it was moved, which is a set of facts that the checker establishes.
And when it dies, the compiler calls a function, which is code. `linear` is the
first without the second. That separation is what later work has to respect,
because Goose's values depend on it:

* A copy of a fixed-size value is a copy of its bytes. An accepted program
  contains no copy of a linear value, so nothing has to be done for one.
* A scope ends without running code that the program did not write. A `defer`
  is written in the program.
* A slot is a valid value of its type at all times, released or not
  ([§9.4](../goose_spec.md#94-type-safe-reuse-and-stale-references)).
* What crosses threads is flat, and what is written by `to_bytes` holds no
  addresses. A linear value does neither.

What is linear is a *claim* on a slot, and never the memory. The pool owns the
memory, and frees it as before.

Three forms differ in who sees to it that a cleanup is not forgotten, and in
who writes it:

| Form | Who insists on the cleanup | Who writes it |
|---|---|---|
| `defer` alone | nobody | the program, at every use |
| `linear` | the declaration of the producer, `-> linear T&` | the program, at every use; the checker verifies that it is on every path |
| affine (section 6) | the declaration of the producer | a declaration, once per kind of handle; the compiler makes the call |

The word `linear` was chosen over `own` for this reason. "Own" promises a
release by the compiler and references that are checked against it, and Goose
has an owner already, the pool or root struct that holds the storage. It also
fixes what the qualifier means: consumed exactly once. The affine form would
not be a later stage of `linear`, but a qualifier with a name of its own.

### 1.3 What it does not promise

* **A reference can outlive the release.** A plain `Node&` that was borrowed
  from a handle still refers to the slot after `release`, and reads whatever
  the slot holds next. It reads a value of the right type, and is a logic
  error and not a memory error. Section 7 is about refusing it.
* **The pool's own fields are open.** Section 2.
* **The plain operations stay beside the linear ones** where the elements hold
  no linear values. `pool.free(i)` accepts the index of a slot that somebody
  holds a handle to, so that slot is freed twice in the end. The guarantee
  covers a pool as far as its slots are taken and released through the linear
  operations. For elements that hold linear values, the plain operations are
  refused.

## 2. Closing a pool's bookkeeping

A pool is a root struct of the library, and its fields are ordinary fields.
This compiles, and gives one slot to two holders:

```goose
import slot_pool;
struct Node { v: i64 }
var pool = slot_pool<Node> {};

fn main() {
    let h = pool.take(Node { v: 1 });
    pool.free_slots.push(0);            // frees the slot that h holds
    let other = pool.take(Node { v: 2 });
    print(h.v);                         // 2
    pool.release(h);
    pool.release(other);
}
```

So what a linear handle guarantees today is "exactly once, unless code outside
the pool writes its fields", which is not a condition that a reader should
have to check. It came with moving the pools from the compiler into a library.

Closing it takes something the language does not have: a way to say that a
struct's fields are written only by the functions declared with the struct, or
only by `trusted` ones. What such a rule has to allow and refuse:

* **Reading stays open.** `u32 in pool.items` names a field, `index_of` is
  called on it, and programs read `items.len`.
* **The elements stay writable.** A program writes `pool.items[i].v`, and
  [35_coro_server](../../samples/35_coro_server.goose) resumes the coroutine
  in `frames.items[slot]`. The rule is about the array (what is pushed, popped,
  cleared, assigned whole) and not about what is in it.
* **A writable reference to a closed field is a write.** Otherwise
  `let f .= pool.free_slots; f.push(0);` is the same hole.

What the syntax is, and whether the unit is the functions declared in the
struct's file, those of its namespace, or `trusted` ones, is open. Pools are
not the only library structs that need it
([root_structs.md](root_structs.md), protecting a library's bookkeeping),
and a coroutine's frame is another thing whose contents its owner should not
write.

This comes before the other additions here. They all build on the claim that
a slot is freed only by a release, and the rule of section 7 cannot be sound
without it.

## 3. Handles that name their pool

A handle in a variable is known to come from a pool, and `release` needs no
check that it goes back to the same one. A handle that is stored in a field of
type `linear T?` is a pointer, and its type does not say which pool. Where it
is taken out of a table, nothing else says it either, and `release` checks as
the program runs that it is a slot of this pool: a subtraction, a remainder
and a compare. A handle of another pool aborts there. A linear relative link,
`linear Node&<u32 in nodes.items>?`, has neither the check nor the abort,
because its type names the pool. It is four bytes, and is loaded by adding the
pool's base.

What is missing is the combination, a pointer whose type names its pool:

```goose
// Not Goose today.
struct Task { node: linear Node& in nodes.items? }
```

It is eight bytes and needs no base to add. The checker would tie it to the
array as it ties a relative link: storing into the field requires a reference
that is known to lead into `nodes.items`, and reading it gives one. For a
global pool nothing else is needed. For a local pool it depends on whether a
type can name a local array, which
[local_index_types.md](local_index_types.md) discusses for index types.

The check is cheap, and it exists only where a handle went through a pointer
field. So this waits until the check shows in a benchmark, or the abort
surprises somebody, or an affine release needs to know the pool (section 6.2).

## 4. Pools that are locals

Three things work for a global pool and not for a local one:

* No type can name a local pool, so handles stored in fields are pointers with
  the check of section 3.
* A local pool whose elements hold linear values must end by `release_all`,
  even where every slot was released. What the compiler checks at the end of
  the scope is that the array `items` is empty. It does not know that the
  pool has a list of free slots, and that a slot in it holds nothing.
* A pool whose elements hold slots of the same pool, such as a tree of nodes
  with `linear Node?` children, cannot shrink
  ([§5.1](../goose_spec.md#51-grow-only-)), so it cannot call `release_all`,
  and cannot be a local at all.

The first is the root of the matter, and has nothing to do with `linear`. The
second could be solved in the library if a struct could say how it ends, and
the third with it. No design for that exists. Global pools have been enough
for the samples and fixtures so far, and a worker's globals are its own, so
this matters only to a function that wants a pool of its own.

## 5. Coroutines that hold something across a wait

### 5.1 Why a frame holds no linear value

At a `yield`, no linear value may be held and no `defer` may be pending
([§7.16](../goose_spec.md#716-coro-fn-coroutines-experimental)). A suspended
frame is a plain value. It may be dropped, and then the end of the block that
would release the value never comes. It may be copied, and then it comes twice.

So what a coroutine needs across a wait is parked outside it, in a linear
field of a pool element:

```goose
struct Conn { fd: i64, need: i64, scratch: linear u8[:] }

var bytes = slice_pool<u8> {};
var conns = slot_pool<Conn> {};

coro fn serve(c: Conn&<u32 in conns.items>) yield Wait resume Event {
    loop {
        bytes.release(replace(c.scratch, bytes.take_slice(c.need)));
        c.scratch[0] = 'x';
        let ev = yield (Wait.Writable { fd: c.fd }) as (Ready, Hangup);
        bytes.release(take(c.scratch));
        if ev == Event.Hangup { return; }
    }
}

// Ends a connection, whether its coroutine has finished or not.
fn close(c: linear Conn&) {
    conns.release(c) { bytes.release(take(it.scratch)); };
}
```

The release block has to empty `scratch`, so a run that the coroutine parked
there is given back whether it was suspended or not. What is left to forget is
the connection itself. If the loop's table holds the connection's handle, as in
`test/coroutines/coro_task_table.goose`, an entry cannot
be dropped without releasing it.

What this costs is that a resource which only the coroutine uses still needs a
field in a struct outside it, and has to be exchanged there with `replace` and
`take`, since after a yield nothing is known about what the field holds. It is
the discipline that growable data follows across a yield as well.

### 5.2 Linear frames and `cancel`

The alternative is a frame that is itself linear. Two rules make it one:

* **At a yield, a `defer` may be pending, and a linear local may be held if a
  pending `defer` claims it.** A coroutine that has such a yield has a linear
  frame. A coroutine without one has a plain frame, as today, and pays
  nothing.
* **`cancel(f)` consumes a linear frame.** The compiler generates it for each
  such frame type, beside the resume function: a switch over the same tag,
  whose branch for a yield loads the locals that the pending `defer` bodies
  name, and runs those bodies, the latest first, as the end of their blocks
  would. Which bodies are pending at a yield is known when the program is
  compiled, so nothing has to be stored for it. On a frame that has not
  started, or has finished, there is nothing to run. A `resume` borrows the
  frame.

Because every linear local at a yield is claimed by a pending `defer`, running
those bodies releases everything that the frame holds. `cancel` never has to
know how something is released. It runs code that the program wrote, where
the program wrote it.

The rest follows from the frame being linear. A copy is refused, so the bodies
do not run twice. A frame that is dropped is refused, so they do not run less
than once. Then the cleanup can be written in the coroutine, next to what it
cleans up:

```goose
// A sketch: this is refused today, and there is no cancel.
coro fn serve(c: Conn&<u32 in conns.items>) yield Wait resume Event {
    loop {
        let scratch = bytes.take_slice(c.need);
        defer bytes.release(scratch);  // at the end of the block, or in cancel
        scratch[0] = 'x';
        let ev = yield (Wait.Writable { fd: c.fd }) as (Ready, Hangup);
        if ev == Event.Hangup { return; }
    }
}

// Ends a task, whether its coroutine has finished or not.
fn end_task(f: linear serve&) {
    frames.release(f) { cancel(it); };
}
```

A coroutine still has no linear parameters: a frame that has not started has
run no `defer`, so nothing could claim them. It borrows its connection, and the
task holds the connection's handle, as in the fixture above. A `defer` body
still does not yield and does not leave by a long-distance return, so `cancel`
runs straight through, on the thread that calls it.

### 5.3 The two forms side by side

| | What is held is parked outside (today) | Linear frames |
|---|---|---|
| where a resource lives across a wait | a linear field of a pool element | the same, or a local that a `defer` claims |
| who releases it when a task is abandoned | the block of the element's `release` | `cancel` |
| the frame | plain: may be dropped, copied, queued, written by `to_bytes` | linear, and none of these, if the body holds something at a yield |
| `defer` in a coroutine | not pending at a yield | anywhere |
| what the compiler generates | nothing | a `cancel` for each linear frame type |

Every program that is written the first way remains valid under the second. So
nothing is lost by waiting until bodies that want to hold a resource across a
wait are common, and the field discipline is what is in their way.

### 5.4 What is not worked out

* **Where it is declared that a frame is linear.** The rule above derives it
  from the body. [coroutines.md](coroutines.md) (judging a frame by its
  header) proposes that everything the checker asks of a frame type follows
  from the header, because a fact that depends on the body makes the compiler
  check the body wherever the type is first used. Under that rule a linear
  frame has to be marked in the header, and the body checked against it.
* **Called coroutines.** A call of a coroutine keeps the callee's frame in the
  caller's, with a tag of its own. If the callee's frame is linear, so is the
  caller's, and the caller's `cancel` at that yield has to cancel the callee
  first and then run its own pending bodies.
* **Recursion.** `cancel` runs code from the body, so a coroutine that cancels
  a frame of its own type, directly or through what it calls, has to be
  refused as one that resumes it is. That also makes cancelling a frame whose
  body is running a compile error.
* **The block of a pool's `release`.** It is complete today when every linear
  field of the element is known to be empty. A frame has no empty value and
  its fields have no names, so `cancel(it)` has to count as emptying it.
* **A finished frame.** It holds nothing, but its type is still linear, so it
  has to be cancelled nonetheless. A `defer cancel(task);` after the literal
  that makes the frame covers it. Whether that is a nuisance in practice is not
  known.

### 5.5 How it would be built and tested

It is the one addition here that generates code: a function per linear frame
type, whose branches emit the pending `defer` bodies as an exit does today. The
rest is in the checker: the frame's class, the rule at a yield, and `cancel`
as a consumer.

The tests are a `cancel` at each yield of a body with nested blocks, of a
frame that has not started, and of one that has finished; a called coroutine
that holds something; and the refusals: a copy, a drop, a queue message, a
release without `cancel`, a linear local at a yield that no `defer` claims. A
program that takes and releases at random and cancels at random points,
counting what is out at the end, would test the generated function as a whole.

### 5.6 Prior art

* **C++** destroys a suspended coroutine through
  `coroutine_handle::destroy()`, which runs the destructors of the variables
  that are live where it is suspended
  ([cppreference][cpp-destroy], [Chen][oldnewthing-cleanup]). `cancel` is that
  operation with `defer` bodies in place of destructors.
* **Zig's** first design for coroutines cancelled a frame by running the
  `defer` and `errdefer` expressions in scope at the suspension
  ([issue 1261][zig-1261]). Its frames could be dropped, so whether they ran
  depended on the owner. A linear frame closes that.
* **Rust** lets a future be dropped or leaked at any point. So a concurrency
  API that borrows cannot rely on a destructor to wait for its children
  ([The Scoped Task Trilemma][boats-trilemma]). Linear types would change that
  and are judged too costly to add to Rust now, and proposals for asynchronous
  cleanup name them as something to build on
  ([Linearity and Control][wuyts-linearity],
  [Asynchronous clean-up][boats-cleanup]).
* **OCaml 5** requires that a continuation is resumed or discontinued exactly
  once, checks at run time that it is not done twice, and does not check that
  it is done at all, so that an abandoned one leaks what it holds
  ([manual][ocaml-effects]).

## 6. Handles the compiler releases (affine values)

### 6.1 What the linear rules refuse

Two shapes that are natural to write are errors.

**An early release beside a `defer`.** The `defer` has claimed `h`, so the
early release is a second one:

```goose
fn f(early: bool) {
    let h = nodes.take(Node { v: 1 });
    defer nodes.release(h);
    if early {
        nodes.release(h);         // error: h is consumed here and by the defer
        return;
    }
    print(h.v);
}
```

Usually the early release can be left out, or the block that holds `h` made
smaller. Where the point is to release before a long wait or a large
computation, the program writes the release on each path instead of the
`defer`.

**A function that builds and may fail.** `make` returns the handle where all
goes well. `check` may leave through it with a
[`return … from`](../goose_spec.md#79-return--from-long-distance-return):

```goose
fn check(v: i64) { if v < 0 { return false from build; } }

fn make(v: i64) -> linear Node& {
    let h = nodes.take(Node { v: v });
    check(v);                         // error: h is still held at this return
    h
}
```

A `defer nodes.release(h)` answers the error, and makes `return h` the second
consumer. The program has to do what can fail before the `take`, or catch the
failure inside `make`. What is wanted is a release only where the function is
left without returning `h`. [scope_exit_cleanup.md](scope_exit_cleanup.md)
(cleanup only on failure) discusses a statement for that, Zig's `errdefer`. The
two answer the same need, so at most one of them should be built.

### 6.2 The design

An *affine* handle is consumed at most once. Where a path ends and the handle
is still held, the compiler releases it. Both shapes above are then accepted:
the early release consumes `h` on its path, and the others release it at the
end; `make` returns `h` on one path and releases it where `check` leaves.

What it takes:

* **A function to call.** The compiler has to know that a slot of a
  `slot_pool` is released by `release`. That is a declaration on the producer
  or on the kind of handle, once per pool type and once per kind of handle from
  C:

  ```goose
  // A sketch: neither the qualifier nor the clause exists.
  fn take<T>(pool: slot_pool<T>&, value: T) -> affine T& released by release;
  ```

* **The pool to call it on.** For a handle in a variable the checker knows the
  pool. For one that was stored through a pointer field it does not
  (section 3), and a release that the compiler writes cannot find it either.
* **Two places to emit it.** The exits of a block that holds an unconsumed
  handle, where the call is emitted as a pending `defer` is, and the release
  of a pool element with an affine field that is still full. A local array of
  affine handles would be walked at the end of its scope. That would be the
  one scope exit whose cost depends on how much data there is.
* **A name.** `linear` means exactly once, so this needs another qualifier.

It makes a call site harder to read than `linear` does, because code runs at an
exit where the source shows none. This is the only destructor-like
thing in this document. Unlike a destructor, it belongs to a kind of handle and
not to plain data, so copying, dropping and moving ordinary values stay as they
are.

One case should stay an error: a producer whose result is dropped without a
name, as in `lock(m);`. With a linear result it is one today. If the compiler
released it there, the guard would be gone at the end of the statement, before
the code it was meant to cover, which is a known mistake with Rust's
`let _ = m.lock()`.

Swift and Mojo have affine values with a linear form on request. Austral has
linear values alone, without exceptions, which is close to what Goose has.

This waits for evidence that the two shapes of 6.1 come up often in real code.

### 6.3 What `defer` is still for

With affine handles, an explicit `defer pool.release(h)` would no longer be
written. `defer` itself would remain:

* for cleanup that the author of a producer cannot know, since it reads the
  locals of the scope, such as the `Finally` block of
  `stdlib/exception.goose`, or
  `scopes.push(s); defer scopes.pop();`;
* for what is done in one place, where a line at the call is less than a type,
  a producer and a release declaration;
* as the mechanism: the affine release would be a `defer` that the compiler
  wrote, under the same rules, and would run in `cancel` like one.

## 7. Refusing references to a released slot

```goose
let h = pool.take(Node { v: 1 });
let r: Node& = h;
pool.release(h);
let other = pool.take(Node { v: 2 });
print(r.v);                              // 2: the slot's next element
```

A release could count as a shrink of the slot, for every plain reference that
was derived from the handle. Such a reference could then not be used after the
release, nor be stored where it could outlive it. The rules for references into
grow-shrink arrays ([§5.2](../goose_spec.md#52-grow-shrink-)) have this shape:
they may be held by variables only, and a shrink is an error while one is still
used afterwards. The new part is a handle as a root of its own, so that a
reference derived from it is rooted at the handle, as `&x` is rooted at `x`.

A pull request ([362](https://github.com/aardappel/goose/pull/362), closed)
tried a cheaper form, a mark on each reference that names the handles it came
from. Inside one function it caught the direct mistake in every shape that was
tried. What else two rounds of review found is what a further attempt has to
answer:

* **Routes the mark did not follow.** A view that was passed to a function
  beside its handle, one that a callee stored in a struct or a global, one that
  a one-line getter returned, one of a run whose handle is a field of an
  element that is still held. Each compiled, and read the next user's bytes.
  Rooting the reference at the handle would let the existing rules for
  parameters, stores and calls carry it.
* **Routes that no such rule can follow.** `bytes.items[..]`, an index and a
  relative link reach the same storage without the handle. The pool's storage
  has to be closed first (section 2), and even then indices and links stay.
* **Valid programs that it refused**: moving a handle into a table while a
  reference to its slot is in use, and replacing a link in a list. Neither
  frees anything. The rule belongs on the operations that free a slot, and not
  on every operation that consumes a handle.
* **Cost.** Checking programs that use no linear value took 1 to 2% longer,
  because the mark was on every value whose origin the checker follows.

For a run that is taken and released in one block,
[scope_exit_cleanup.md](scope_exit_cleanup.md) (scoped pool allocations) has a
narrower form, which roots the run at the variable that declares it.

It may also be that this is not worth a static rule. A stale read gives a value
of the right type, which is the bargain that pools make everywhere in Goose.
What catches it without the checker is a generation: a counter in each slot
that a handle carries and that each lookup compares. The standard library has
no such pool today, and one could be written in it.

What the rule could not give is the knowledge that *no* other reference to the
bytes exists. Reinterpreting them, or handing them to another process, would
need that ([issue 221](https://github.com/aardappel/goose/issues/221)).

## 8. Places a linear value cannot go

### 8.1 What is refused

| Place | Why it is refused |
|---|---|
| a field or a global whose type has no empty value, such as `linear Window` for a struct, or `linear u64` | `take` has nothing to leave behind |
| an enum's payload | `match` binds a payload by value, and assigning the enum replaces it |
| an element of a fixed-length array | elements enter and leave one at a time, by `push` and `pop` |
| a field of a root struct that is not an array | not built |
| a value of a [dictionary](../stdlib.md#dictionary) | its table is an array in a plain struct, and its code copies values |
| an element of a `slice_pool` | nothing in the program says that each element of a run was emptied |
| a queue message, a `thread_spawn` argument, `to_bytes` | the receiver could not release into the sender's pool |

The last is a property of threads, and stays. The others are restrictions of
what has been built, and could be lifted where a program needs it.

### 8.2 Handles without an empty value

This is the restriction that is met first outside the pools. A handle that
comes from C, or from a library that numbers its objects, is a small struct or
an integer. `linear Window?` does not help, since an optional is a reference
that may be null, and there is no optional struct. So a program can hold its
window in a local of `main`, but not in its `App` struct and not in a global.
A growable array of at most one element works, and says something else than
is meant:

```goose
struct Window { id: u64 }
extern fn win_open() -> linear Window;
extern fn win_close(w: linear Window);

var window: (linear Window)[>..<] = [];
```

What is needed is a value of the type that holds nothing. For an integer or a
struct with a generation there usually is one, a zero that the library never
gives out. Whether the declaration of the type names it, so that `take` leaves
it and a comparison with it is known to mean empty, or whether Goose gets an
optional for values, has not been designed.

### 8.3 Runs of handles, and trees

[26_file_tree](../../samples/26_file_tree.goose) is a tree whose nodes are
slots of one pool, and whose child lists are runs in another. A node's run can
be a linear field, so releasing a node cannot forget it. The links in the run
cannot be linear, since a `slice_pool` refuses such elements: ending a run
would drop what its elements hold. So nothing checks that the children of a
node are released with it.

The block of `release` could be called for each element of a run, as
`release_all` calls its block for each element of a pool. Then a node would own
its children, and the block that releases a node would have to release them.
What has to be settled is `resize`, which copies a run where it moves it, and
drops elements where it shrinks one.

### 8.4 A handle from a plain reference

The same sample reaches a node through plain links, and to release one it needs
a handle. No operation of a pool turns a reference back into one. A general
`handle_of` was left out of the library, because it can make a second handle to
a slot that somebody holds, and the exactly-once guarantee would then depend
on every use of it. A program that needs it writes a `trusted fn` of its own,
and vouches for it there.

An operation of `slot_pool` that checks what can be checked, that the
reference leads to a slot of this pool and that the slot is not free, would be
safer than each program's own. The second check needs to know which slots are
free, which `slot_pool` does not record per slot. And it cannot tell that
nobody holds a handle already. If section 8.3 is built, trees may not need it.

### 8.5 Dictionaries, and removing many elements

A dictionary of linear values needs operations that move values in and out,
in place of copying them. That is library work, once its table may hold them.

Removing many elements of an array at once (`clear`, `pop_n`, a shrinking
`resize`) is refused, since it would drop what they hold. A loop of pops
replaces it, and can be written once as a function:

```goose
fn drain<T, F>(xs: T[>..<]&) { while xs.len > 0 { F(xs.pop()); } }

drain(sessions) { s: linear Conn& => conns.release(s); };
```

The type on the block's parameter is needed where the elements are handles, as
an untyped parameter borrows. The standard library has no such function.

## 9. Handles outside the pools

The two pools are the only producers of linear values in the standard library.
Its other modules return handles that a program can forget to give back:
buffers and textures of `gfx`, the worlds, bodies and shapes of `physics`, the
contexts of `ui`. They are ordinary structs with a generation, so that a use
after the release is reported, and a missing release is not.

A producer that returns a linear value is worth its declarations for what has
many call sites, such as pools, windows, files and locks. For what is opened
once, a `defer` at the call is enough.
[scope_exit_cleanup.md](scope_exit_cleanup.md) (handles that say they are
owned) discusses which modules would gain. These handles are kept in fields,
elements and globals, so section 8.2 comes first: a mesh cannot hold a
`linear Buffer` today.

## 10. Order

1. Closing the pools' fields (section 2). The guarantee has an exception until
   then, and it is useful without the rest.
2. Empty values for handles that are structs or integers (section 8.2), if
   `linear` is to be used for more than pools.
3. Linear frames (section 5), when programs want to hold a resource across a
   wait and the fields are in their way. The server benchmark in
   [coroutines.md](coroutines.md) (the library on top) is where that would
   show first. If frames are to be judged by their header, that comes before.
4. Affine handles (section 6), when the two refused shapes turn out to be
   common.
5. Handles that name their pool (section 3), when the check shows in a
   measurement, or with 4.
6. References to released slots (section 7), if at all, after 1.

What pools as locals need (section 4) has no design yet, and should have one
before the feature is no longer called experimental.

## 11. Open questions

* What the unit is that may write a closed field (section 2).
* Whether a pool should be able to say that its slots are taken and released
  through the linear operations only, so that a plain `free` is refused for it
  (section 1.3).
* How a library's struct could say when it is empty, so that a local pool can
  end without `release_all` (section 4).
* Whether a finished linear frame has to be cancelled (section 5.4).
* What the empty value of a handle is that is a struct or an integer
  (section 8.2).
* Whether the elements of a run may be linear (section 8.3), and whether a
  pool should offer a handle for a slot that is reached by a plain reference
  (section 8.4).
* Whether stale references are worth a static rule, or a pool with generations
  is the better answer (section 7).

## 12. Considered and not chosen

* **Destructor types**, where the compiler releases a value wherever it dies.
  It would have to find every such place, in every container and on every
  path, and the values that hold one could no longer be copied and dropped as
  bytes. [scope_exit_cleanup.md](scope_exit_cleanup.md) (what was considered)
  has the list of what that touches.
* **A pool that is given a function for releasing its elements**, stored with
  the pool. The function would need the other pools it releases into, and Goose
  has no function values at run time. The block of `release` is written where
  those pools are in reach.
* **A check at run time that a freed element's linear fields are empty**, in
  place of the checked block. It would turn a leak into an abort, where the
  block makes it a compile error.
* **An untyped `let b = a` that moves.** An untyped parameter borrows, so the
  same shape would have meant two things. The move is written with the type.
* **A flag in the frame for each `defer`** of a coroutine, so that the end of
  the block runs it in whichever resume gets there. It does nothing for a frame
  that nobody resumes, which is the problem.

The idea of a type whose values are used exactly once is Wadler's
([Linear types can change the world!][wadler]). Rust's async working group
distinguished the two meanings of the word as section 1.2 does: that a value
may not be ignored, or that its destructor is guaranteed to run
([notes][wg-async-linear]).

## References

[wadler]: https://homepages.inf.ed.ac.uk/wadler/topics/linear-logic.html "Wadler: Linear types can change the world! (1990), and related papers"
[ocaml-effects]: https://ocaml.org/manual/5.2/effects.html "OCaml 5.2 manual, chapter: Effect handlers (one-shot continuations, discontinue, leaks of unresumed fibers)"
[wg-async-linear]: https://hackmd.io/@wg-async/ryDIrSATn "Rust wg-async notes: two readings of linearity (type-system must_use, or Drop guaranteed to run)"
[wuyts-linearity]: https://blog.yoshuawuyts.com/linearity-and-control/ "Wuyts: Linearity and Control (March 2023)"
[boats-trilemma]: https://without.boats/blog/the-scoped-task-trilemma/ "boats: The Scoped Task Trilemma (April 2023)"
[boats-cleanup]: https://without.boats/blog/asynchronous-clean-up/ "boats: Asynchronous clean-up (February 2024)"
[cpp-destroy]: https://en.cppreference.com/w/cpp/coroutine/coroutine_handle/destroy "std::coroutine_handle::destroy"
[oldnewthing-cleanup]: https://devblogs.microsoft.com/oldnewthing/20211007-00/?p=105777 "Chen: C++ coroutines, the cleanup path destructs the variables live at the point of suspension (October 2021)"
[zig-1261]: https://github.com/ziglang/zig/issues/1261 "Zig issue 1261: cancel of a coroutine at a suspend point runs defer and errdefer in scope"
