# Cleanup at scope exit

<details>
<summary>Table of contents</summary>

- [What Goose has today](#what-goose-has-today)
- [Judging a deferred body where it runs](#judging-a-deferred-body-where-it-runs)
  - [The hole](#the-hole)
  - [The design so far](#the-design-so-far)
- [Fewer restrictions on the body](#fewer-restrictions-on-the-body)
- [Cleanup only on failure](#cleanup-only-on-failure)
- [Handles that say they are owned](#handles-that-say-they-are-owned)
- [Scoped pool allocations](#scoped-pool-allocations)
- [Pool finalizers](#pool-finalizers)
- [Open questions](#open-questions)
- [What was considered and not chosen](#what-was-considered-and-not-chosen)

</details>

Goose frees memory by resetting stack pointers when a scope ends, and runs no
code of its own there. What still needs a release is what is not scope-shaped
memory: slots and runs of a pool, handles into a C library, and state that
was changed for a while. This note is about how a program makes sure that
such a release happens, and what could be added to help it.

## What Goose has today

Two features divide the work:

* **`defer`** says *when* a release runs. Its body runs at every exit of the
  block it is written in, a `return … from` passing through included, latest
  first, and after a returned value has been built
  ([spec §6.6](../goose_spec.md#66-defer),
  [reference](../reference.md#defer)). `exception::try` has a form with a
  `Finally` that is built on it
  ([stdlib](../stdlib.md#exception)).
* **`linear`** says *that* a release has to happen. A `linear` handle must be
  passed on exactly once on every path
  ([spec §5.5](../goose_spec.md#55-linear-handles-experimental), experimental).
  The library's `slot_pool` and `slice_pool` hand such handles out with
  `take` and take them back with `release`. The release of an element that
  itself holds handles takes a block, and the compiler checks that the block
  takes each of them out. A `defer` that releases a handle claims it for every
  exit.

`linear` is checked and then erased. So all the code that runs at an exit is
code that the program wrote there. [ownership.md](ownership.md) is about the
handles themselves, and about the affine form of them, for which the compiler
would write the release.

The body of a `defer` is restricted, and the restrictions are checked:

* it cannot leave the body, by `return`, `break` or `continue`;
* it cannot reach a `return … from` or a catch, not even one that is
  contained in a function it calls, since the body may run while another such
  return is on its way through the frame;
* it cannot name or reach a local that the function returns by name, since
  that value is already complete at its destination;
* in a coroutine, no `yield` may happen while a `defer` is pending
  ([coroutines.md](coroutines.md)).

Nothing runs where no exit happens: an `abort`, `exit`, or a worker that is
stopped.

## Judging a deferred body where it runs

### The hole

A body is checked where the `defer` is written, but it runs later, and it
reads variables as they are then. What the block stores between the two is
not seen by the check. This program is accepted, and prints `XXXXX`, from
memory that was freed and used again:

```goose
struct Holder { s: const u8[:] }

fn main() {
    var kept: const u8[:] = "";
    {
        var inner: u8[>..] = [];
        inner.append("hello");
        var h = Holder { s: "abc" };
        {
            defer { kept = h.s; }     // checked while h.s is "abc"
            h.s = inner[..];
        }
    }
    var other: u8[>..] = [];
    other.append("XXXXX");
    print(kept);
}
```

With the same assignment written after the store and no `defer`, the compiler
refuses it (§9.2). The same happens with an optional reference that is bound
after the `defer`, and with a body that stores through a parameter.

Shrinks have the same problem. The checker judges a deferred shrink of a
grow-only array again at the exits that run it, against what is still used
after them (`DeferShrinksLeaving`) and against the value that a `return`,
`break` or tail carries out (`DeferShrinksAtExit`). But it takes the array
from the check at the `defer`, so a reference that was re-pointed since then
is missed, and some exits are not covered: the tail of a function or of a
function value, and the end of a coroutine. In
[issue #617](https://github.com/aardappel/goose/issues/617) there are some
fifteen programs that compile and then read what a cleared array held before.
The shortest is a function that returns a view of what it clears:

```goose
fn f(b: u8[>..]&) -> const u8[:] {
    defer b.clear();
    b[..]                    // accepted; `return b[..];` is refused
}
```

There is also a cost in the other direction, since the check at the `defer`
refuses programs that are fine. In `let s = a[..]; defer a.clear(); print(s);`
the read comes before the clear, but the clear is judged as if it ran first.

This is the most important item in this note, since it is the only one where
the compiler accepts a program that it should not.

### The design so far

Checking a copy of the body again at every exit is not enough. The copy looks
its names up again, so a variable declared after the `defer` with the same
name hides the one that was meant. It also counts the reads that a running
body has already done as later uses, and refuses valid programs.

The way out is to split the two things that the check does now:

* **What the body means is settled at the `defer`**: which declaration each
  name denotes, which overload each call selects, the types and conversions.
* **What the body does is judged at the exits that run it**: its reads,
  stores, rebinds, growths and shrinks.

The outline in the issue has these parts:

1. The check at the `defer` records the operations of the body in order, with
   the variables, callees and types it resolved. Nothing is looked up by name
   at an exit.
2. One function handles an exit, and is called from every kind of exit: the
   end of a block, a function and a function value, `break`, `continue`,
   `return`, a long-distance return, and the end of a coroutine. It replaces
   the two functions above. It holds the value that the exit carries out as
   an operand that is still in use, and runs the recorded bodies in the order
   they execute, each on the state that the one before it left.
3. What counts as used after a deferred shrink is the rest of the running
   body, the bodies still to run at this exit, and what follows the exit.
4. A store or rebind in a body takes effect when it happens, so that it is
   seen by the bodies after it and by the code after the block.
5. A call in a body is the hard part. Its specialization was checked for the
   arguments at the `defer`, and what is on record for it may not cover the
   arguments at the exit. An optional parameter that was null at the `defer`
   is an example: the recorded callee clears nothing. The arguments have to
   be classified again at each exit, the record reused where they agree, and
   the callee checked anew where they do not. The code that is generated then
   has to hold for every exit.
6. The stores of a body that is judged at several exits need an identity, so
   that a caller does not count one of them as made before a shrink at
   another exit.

The spec has to be clear first about one thing on which the rest depends:
whether the operations of a deferred body happen, for the rules of §5.1, §5.2
and §9.2, where the `defer` is written or where the body runs. §6.6 says that
the body is evaluated at the exit, but also speaks of "any shrink written
after the `defer`". The outline takes it that they happen where the body
runs.

The programs in the issue are the tests, together with the two valid programs
that a naive check at the exit refuses. Until this is done, a proposal here
that puts more code into `defer` bodies makes the hole easier to reach.

## Fewer restrictions on the body

Two of the restrictions are stricter than they have to be. Both can wait for
a cleanup that needs it; none in the samples or the library does.

**Contained exceptions.** A body cannot call a function that throws and
catches internally, however deep. A long-distance return in flight is held in
one thread-local flag, `gs_rf`, and in the channels of its target. An inner
catch clears the flag, and then the outer return would be taken for a normal
one, without an error. The restriction could be relaxed by saving the flag
before each body, clearing it, and restoring it afterwards. That is right for
an inner return with *other* targets, since their channels are distinct. It
is not enough for a body that enters the same target again, because it would
overwrite the values in flight. So the relaxation also needs a check that the
targets the body can reach and those that can pass through the frame are
disjoint. A return that leaves the body stays forbidden either way.

**Reading the result.** A body cannot name the local that the function
returns, so this is an error:

```goose
fn load(path: u8[:]) -> u8[>..] {
    var out: u8[>..] = [];
    defer print("loaded ", out.len, " bytes");     // error today
    ...
    return out;
}
```

A write would change what the caller receives after its length was recorded,
but a read is harmless. To allow it, the check has to tell reads from writes
(through references and calls as well), and codegen, which places a returned
local at its destination only if the `return` is its last use, has to know
that a read in a `defer` does not count.

## Cleanup only on failure

Zig's `errdefer` runs only when a scope is left by an error. In Goose that
would be a long-distance return passing through, which the code generator
already emits as a path of its own (`PropagateReturn`).

What makes this worth more than it used to be is `linear`. A builder that
takes a handle, fills it with the help of something that may throw, and
returns it, cannot be written directly:

```goose
fn build(p: Parser&) -> linear Node& {
    let n = nodes.take(Node { .. });
    parse_into(p, n);        // error: n is still held if this throws
    return n;
}
```

A `defer nodes.release(n);` settles that call, but it claims `n` for every
exit, and then the `return` is an error too. So is taking the handle back
out of an optional that a `defer` would release. What remains is to do all
the work that can fail before the `take`, or to catch inside `build`,
release there, and report the failure in the result. Throwing it again from
the catch is refused for the same reason as the first call. A form that
claims the handle for the failing exits only would close the gap:

```goose
    let n = nodes.take(Node { .. });
    errdefer nodes.release(n);     // proposed
    parse_into(p, n);
    return n;
```

For the checker, it would satisfy the test for a call that may return past a
held handle (`CallMayPropagate`), and nothing else: at every other exit the
handle is still the program's to consume. For codegen, it is a deferred body
that only `PropagateReturn` emits. Everything the restrictions above say of a
`defer` body applies to it, and so does the hole.

Two things are not clear-cut:

* A block's own `return` leaves through the function that runs the block, by
  the same path as a throw. For that function it is not a failure as such:
  `with_node() { return it.v; }` would run the `errdefer`s of `with_node`.
  Whether that is wanted has to be decided. The two cannot be told apart by
  the path, only by which target the return has.
* Failure in Goose is just as often an ordinary `return` of a null, a `false`
  or a `-1`. An `errdefer` does not see those, and such an exit has to
  release by hand.

The affine form of a handle, which the compiler releases wherever it is
dropped, covers both cases without a new statement, at the price of a release
that is not visible in the source. It is discussed in
[ownership.md](ownership.md). The two answer the same need, so at most one of
them should be built.

## Handles that say they are owned

The handles of the `gfx`, `audio`, `ui` and `physics` packages are plain
structs with a generation. Using a released one is reported, but forgetting a
release is silent. The same goes for a slot from a pool's `alloc_ref`. In a
scope, `defer` puts the release beside the acquisition, and the samples do
that for windows, ui contexts and physics worlds. For handles that live in
elements and globals across frames, nothing helps. `30_mini_minecraft`
releases a chunk's two buffers by hand before it builds the mesh again, and
`31_mini_doom` does so before it grows a buffer.

If the packages returned `linear` handles, a forgotten release would be an
error. For a handle in a local variable, the language has what is needed. For
one in an element or a global it does not yet: a linear field needs an empty
value that `take` can leave behind, and a struct such as `gfx::Buffer` has
none, so a mesh cannot hold a `linear Buffer`.
[ownership.md](ownership.md) discusses that (handles without an empty value).
It comes first, because the buffers in elements are the ones that `defer` does
not help. The other costs are that every program that uses the packages has to
be changed, and that a table of meshes has to be a growable array, since a
fixed array cannot hold linear values.

The `os` module has no handles at all: it reads and writes whole files and
ranges of them. When it grows streaming files, or the library grows sockets or
child processes, the functions that open them should return `linear` handles
from the start. The `defer` then claims the handle, and one that stands for a
failed open is closed like any other:

```goose
fn count_lines(path: u8[:]) -> i64 {
    let f = os::open(path);          // proposed: returns a linear File
    defer os::close(f);              // does nothing for one that is not open
    guard f.id != 0 else { return -1; }
    var n = 0;
    var line: u8[>..] = [];
    while os::read_line(f, line) { n++; line.clear(); }
    return n;
}
```

## Scoped pool allocations

For a run or a slot that is taken and released in the same scope, two lines do
the job today, and leaving out the second is an error:

```goose
let tmp = bytes.take_slice(n);
defer bytes.release(tmp);
```

What they do not prevent is a view that outlives the release. A slice of `tmp`
is rooted at the pool, not at `tmp`, so it can be stored anywhere that the
pool outlives, or returned:

```goose
fn first_half(n: i64) -> const u8[:] {
    let tmp = bytes.take_slice(n);
    defer bytes.release(tmp);
    for i in n { tmp[i] = 'a'; }
    return tmp[..n / 2];             // accepted: a view of a released run
}
```

The caller then reads whatever the pool puts there next. That is memory-safe,
since it is still a `u8` of the same pool, but it is wrong.

A scoped form would root the run at the variable that declares it:

```goose
scoped let tmp = bytes.take_slice(n);   // proposed: released at block end
```

Everything else follows from rules that exist. The store rule refuses to keep
a view of `tmp` anywhere that outlives it, the return rule refuses the
`return` above, and a function that is given `tmp` is specialized for that
root and gets the same checks. A manual release would be an error. The
release itself is the `defer` above, written by the compiler.

The library cannot do this. A function's result can only be rooted at what the
function was given, which is the pool. So the compiler would have to know of
the form, and of the function that releases what the initializer took. Growing
such a run with `resize` moves it, which would have to be an error, or be
assigned back to the same variable. An index from `alloc_index` cannot be
scoped, since an integer escapes freely.

Treating every release as a shrink of the pool would also catch the example,
but it would forbid every other view into the pool as well, wherever the
checker cannot tell them apart. [ownership.md](ownership.md) discusses that
rule.

Nothing in the repository has been bitten by this. A local growable array is
the usual scratch space, and its views are checked already. A scoped run is
only needed where the scratch has to be in the pool's address space.

## Pool finalizers

A finalizer is a cleanup that belongs to a pool: it says what else to give
back when a slot is. Two shapes in the repository would use it. A node in
[26_file_tree](../../samples/26_file_tree.goose) owns a run of links in
another pool, and each node of the cache in
`bench/kostya/goose/src/cache_simulation.goose` owns two strings. Both free
them by hand, next to the free of the node.

`linear` covers most of this now. If a node's run is a `linear` field, a
release of the node must take the run out of it, so it cannot be forgotten. It
does not cover:

* **An element that is only reached by a plain link.** The nodes of the file
  tree are linked by references in the runs, and to release a child, a program
  needs its handle. A run cannot hold linear links (`slice_pool`
  refuses elements that hold linear values), and a pool has no operation that
  turns a reference back into a handle. Two `trusted fn`s of the program's
  own can stand in, one that puts a handle away as a plain reference and one
  that makes a handle again, and then the program vouches for both.
* **Writing the release once.** Each `release` of a node takes a block that
  takes its fields out. A function around the two does the same job, and a
  release that goes past it and forgets a field is an error.
* **Releasing everything that is live when a pool goes away.** For handles
  into a C library that matters. `release_all` with a block does it for pools
  whose elements hold linear values.

A finalizer would have to be attached to the pool. When pools were a kind of
array declaration, a block after the declaration could have been its place.
The library's pools are ordinary root structs, and a struct cannot hold a
function value. The remaining place is the type of the element, which is a
destructor that only a pool runs. The function would also have to reach the
other pool, which is easy for a global and needs a parameter otherwise, as in
the cache.

So this is not worth building as things stand. What would help the first case
above is smaller: an operation of `slot_pool` that gives a handle for a slot
that is reached by a plain reference, checked as far as it can be when it
runs, and a decision on whether runs may hold linear links. Both are
questions for [ownership.md](ownership.md).

## Open questions

* Do the operations of a deferred body happen where the `defer` is written or
  where the body runs? The section on judging bodies needs the answer in the
  spec.
* Does an `errdefer` run when a block's own `return` passes through? And is
  it needed at all, if affine handles come?
* Should each exit keep its own copy of the deferred bodies? Codegen emits a
  body again at each exit that runs it (`EmitDeferBody`). Bodies are mostly a
  single call, so this is cheap. If large bodies with many exits turn up, one
  cleanup label per scope, with a variable that says where to go next, is the
  usual alternative.

## What was considered and not chosen

**Destructor types**, as in C++ and Rust: a type says what to do when a value
of it dies, and the compiler calls that. A forgotten release becomes
impossible, and cleanup composes into containers. It was rejected for its
costs:

1. A new class of value. Exactly one owner must run the destructor, so a
   fixed-size value could no longer be copied freely, and every rule about
   destinations would have to know.
2. Destruction at every removal: `pop_n`, `resize`, `clear`, reassignment, a
   pool's free, and the death of a container, which becomes a walk over its
   elements. The library's containers were written for plain values and would
   all need an audit.
3. Results that are abandoned half built, when an exit is taken while the
   destination holds part of a value. The exit would have to destroy the
   finished part.
4. Everything that copies bytes: thread arguments, queues, `to_bytes` and
   `from_bytes` would have to exclude such types.
5. Destruction twice, for a pool slot that is freed twice.
6. Cost that is not visible in the source: calls and loops at the end of a
   scope, which the language promises not to have.

`linear` was built instead. It takes on the first and the fourth cost, in a
form that only the checker sees, and avoids the others by leaving the release
to the program.

**Other forms of `defer`.** It is bound to the block and not to the function,
because a block is what owns storage in Goose, and a function-scoped `defer`
in a loop piles up until the function ends, as it does in Go. Its body is
evaluated at the exit, and not in part at the statement as Go's arguments are,
since that is a second rule to remember.

**A `finally` in the library alone** cannot work. A callback can run after a
normal completion and after a catch, but not when a block's `return` or a
`return … from` passes through the helper. That takes `defer`.
