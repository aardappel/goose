# Root structs and library pools: what is still open

<details>
<summary>Table of contents</summary>

- [What Goose has today](#what-goose-has-today)
- [What still keeps `reusable` in the language](#what-still-keeps-reusable-in-the-language)
- [Snapshots of owners](#snapshots-of-owners)
- [Nested owners](#nested-owners)
- [Constant arrays of owners](#constant-arrays-of-owners)
- [Functions that return an owner](#functions-that-return-an-owner)
- [Owner identity across calls](#owner-identity-across-calls)
- [Deeper component paths in types](#deeper-component-paths-in-types)
- [Protecting a library's bookkeeping](#protecting-a-librarys-bookkeeping)
- [Other pool libraries](#other-pool-libraries)
- [Testing and measuring](#testing-and-measuring)
- [What was considered and not chosen](#what-was-considered-and-not-chosen)

</details>

A `root struct` groups several resizable arrays and fixed fields under one
owner, each array on a data stack of its own. The standard library's pools,
`slot_pool<T>` and `slice_pool<T>`, are root structs. This note is about what
an owner cannot do yet, and about what is left before the pools can replace
the deprecated `reusable` arrays altogether. What exists is specified in [spec
§3.2](../goose_spec.md#32-structs) and
[§3.4](../goose_spec.md#34-placement-rules-what-may-contain-what), and
described for users in the [reference](../reference.md#root-structs) and the
[standard library documentation](../stdlib.md#slot_pool).

## What Goose has today

An owner is a local or global variable, constructed directly by the literal
at its declaration:

```goose
struct Token { start: i64, len: i64 }

root struct ParserState {
    tokens: Token[>..] = [],
    work: i64[>..<] = [],
    position: i64 = 0
}

fn parse(state: ParserState&, input: const u8[:]) {
    state.tokens.push(Token { state.position, input.len });
}

fn main() {
    var parser = ParserState { .. };
    parse(parser, "x = 1");
    print(parser);
}
```

Functions take an owner by reference. A reference to an owner can be stored,
returned, captured and optional, under the ordinary lifetime rules. Every
component is a region of its own to the checker: growing `tokens` does not
disturb a value under construction in `work`, and shrinking `work` is not
refused because of a reference into `tokens`, even where the two have the same
element type. Types can name an array of a global owner
(`Node&<u32 in pool.items>`, `u32 in pool.items`).

An owner is never copied, moved, compared or serialized as a whole, and no
code runs when its scope ends. Three properties are what the extensions below
have to keep or replace:

* **Stacks are counted statically** (spec
  [§10.3](../goose_spec.md#103-stack-assignment-deterministic-recipe)). The
  number of stacks an owner takes follows from its type. A number of owners
  that depends on run-time data is outside what root structs can express, and
  is the subject of [owning_dynamic_data.md](owning_dynamic_data.md) (bounded
  independent dynamic stacks).
* **A component is an identity**, made of the owning declaration and a field.
  Every relaxation of placement has to say what the identities of the new
  owner's components are, including where an index chooses between owners.
* **A descriptor is not a value.** The control record of an owner holds
  headers and stack handles, and copying it would make two owners of one
  storage. A snapshot, a move or a result has to construct the destination's
  components instead.

The first property also decides about frames and recursion: an owner with a
resizable component may not live across a `yield` or across a call into its
function's own cycle, because either would need a set of stacks for each
activation. An owner declared outside and passed in by reference is the
pattern for both.

## What still keeps `reusable` in the language

The builtin `reusable` and `reusable[]` arrays are deprecated in favor of the
two pools, and still compile without a diagnostic. The
[migration guide](../stdlib.md#migrating-from-reusable) covers the
replacements. Three things that the builtins do have no equal replacement yet.

**A worker that uses a global pool.** At a spawn, each global that the
worker's program uses is copied into the new program instance. A global
`reusable` array is copied with its freelist, so the worker goes on allocating
where the spawning instance stopped, and so does a worker that this worker
spawns (`test/threads/thread_globals.goose`). A pool of the library is a root
global, which a worker cannot use at all:

```text
thread programs cannot copy root global g (reached from thread_fn w);
construct worker-local state instead
```

What works today is to send the pool's arrays as separate arguments and to
build a new owner from them in the worker, as
[samples/32_pool_worker_snapshots.goose](../../samples/32_pool_worker_snapshots.goose)
does. For a `slice_pool` that means naming the types of `slice_pool_detail`,
which are not part of the library's interface. The [next
section](#snapshots-of-owners) is about closing this gap.

**A compile error for a run freed into the wrong pool.** `free_slice` and
`realloc_slice` of a `reusable[]` array refuse a slice that is known to be
rooted at another array. The library functions find the run with
`range_index`, which checks when it runs, so the same mistake compiles and
then aborts:

```text
goose runtime error: slice_pool.free_slice: slice is not from this pool
```

A slot freed into the wrong pool is an error at compile time with the library
as well, because `free_ref` uses `index_of`. For slices the checker has the
same knowledge of the argument's roots. What is missing is a way for a library
function to ask for an error where the slice cannot be from the pool, while
leaving to run time the cases where it may be.

**Speed where allocation dominates.** `slot_pool` is as fast as `reusable` or
faster: 0.91 to 0.93 of its time under Clang, 0.975 under TinyCC and 1.00 to
1.01 under the JIT ([slot_pool.md](../../bench/slot_pool.md)). `slice_pool` is
at parity under Clang and slower where TinyCC compiles the program: 7 to 9%
standalone, and 12 to 15% for JIT totals, which include compiling the
library's code ([slice_pool.md](../../bench/slice_pool.md)). One application
workload measures a difference under Clang as well, the cache simulation of
the LangArena port, at about 10%
([pool_workloads.md](../../bench/pool_workloads.md)). It keeps its strings in
a `reusable[]` array for that reason, the only program in the repository that
does besides tests and the benchmarks of the pools themselves. Clang does not
inline the small function that allocates a string when the pool is the
library's, since every check in the inlined body has a call that aborts, and
those count towards the size that Clang judges. Three changes to the compiler
would each help, and none is specific to pools:

* carrying what the span check has established about a run's position into the
  loop that fills it with default values, so that the loop's own checks go;
* an abort site that costs the caller less code;
* inlining a small function whose size comes from an `inline fn` inlined into
  it.

A small slowdown alone does not justify keeping an allocator in the language.
Once the first two gaps are closed, or accepted, the remaining steps are a
deprecation diagnostic, and then the removal of the syntax, of the pool
parameters in the calling convention, and of the runtime's second copy of the
span tree.

## Snapshots of owners

An owner has no contiguous image, so nothing in Goose copies one: not a spawn,
not a queue, not `to_bytes`. For serialization this is a small loss. Each
array of an owner has an image of its own, a program can append several images
to one buffer, and the result of `from_bytes` can initialize a component:

```goose
var pool = slot_pool<Node> { items: from_bytes<Node[>..]>(image) };
```

Such an image holds the items and not the freelist, as an image of a
`reusable` array does. A coordinated snapshot of a whole pool is a data format
that a library can define on top of this. What a program cannot do from the
outside is keep `slice_pool`'s span tree private, or check that a loaded tree
describes the loaded items, so a `save` and a `load` belong in the pool
modules if a program needs them.

For workers the compiler has to do it, since the copy happens at the spawn.
The narrow design covers globals only:

* Each component of a root global that the worker's program uses is copied as
  if it were a global of its own, all of them at the same spawn. The new
  instance constructs its own owner from the copies. The descriptor is never
  copied.
* The conditions are those of any global that a worker uses (spec
  [§11.2](../goose_spec.md#112-concurrency)). A component that holds
  references of any kind, or `linear` values, makes the owner uncopyable, and
  the error names the field.
* Index types that name a component of the owner stay valid, because the copy
  has the same lengths.
* An owner, or a reference to one, passed as an argument or sent through a
  queue stays an error. A thread's arguments are values, and an owner is not
  one.

This gives `slot_pool<T>` and `slice_pool<T>` with flat elements what the
builtins have. [local_index_types.md](local_index_types.md) (a root global in
a worker) needs the same step for a different reason, that a library's context
can then be used once per worker, and estimates it at about 250 lines.

Tests should cover the freelist's order after the copy, a worker that spawns a
worker, a run allocated in the copy next to one freed before the spawn, an
owner with one component that cannot be copied, and an owner that the
worker's program does not use, which must not be refused.

## Nested owners

An owner cannot hold another by value, so the state of a program cannot
contain its pools:

```goose
root struct App {
    docs: slot_pool<Document> = slot_pool<Document> {},   // refused today
    recent: i64[>..] = []
}
```

```text
root struct slot_pool<Document> can only be owned by a local or global
variable; nested root owners are not supported
```

Today either the arrays of the inner owner are repeated as fields of the outer
one, which gives up the inner owner's functions, or the inner owner is
declared separately and the outer one holds a reference to it. An ordinary
struct with a resizable tail, such as a `dictionary`, is allowed as a field,
because it is one region.

Nesting does not need new kinds of storage. The stack requirement of an owner
is the sum over its fields, a nested owner contributes the sum over its own,
and the total is finite because a type cannot contain itself by value. The
work is in the checker, whose component identity is an owner and *one* field.
With nesting it is a path, and these parts have to follow it: projection
(`app.docs.items`), references to the inner owner (`app.docs` passed to a
function that takes a `slot_pool<Document>&`), the summaries of what a
function grows, shrinks and stores, and the rule that a view inside one
component excludes the sibling components. A reference to an inner owner is
the hardest of these, since it is a whole owner to the function that receives
it and a component to the caller.

Points to define before relaxing the placement rule:

* **Initialization.** The outer literal has to construct the inner components
  in place, once each and in declaration order, as it does for the fields it
  can have today.
* **Assignment.** Assigning an owner as a whole is refused today. It has to be
  decided whether an inner one is any different.
* **Diagnostics.** An error that names a component by an owner and a field has
  to name the path.

An ordinary struct would still not be able to contain an owner. Such a struct
is a contiguous value that can be copied, and containing an owner would change
that without a word in its declaration.

## Constant arrays of owners

`slot_pool<Item>[8]`, one pool for each of eight categories, is refused today:
an owner cannot be an array element. For a length known at compile time the
number of stacks is still static, the owner's own requirement multiplied by
the length. An index known only at run time then selects a descriptor, and
through it a set of stacks.

The storage is simple and the rules around it are not:

* **Positions.** Whether such an array may be a field of an owner as well as a
  variable. That is nesting, so it should come after it or with it.
* **Identities.** With a constant index, a component is known exactly. With a
  run-time index it may be that component in any of the elements, so an
  operation that needs to know one array (`index_of`, a shrink) has to treat
  all elements as candidates, and two different indices may be the same
  element.
* **Whole-array references and iteration**, and whether a slice of owners
  exists at all.
* **Initialization** by a fill literal, which has to construct each element
  separately, since it cannot copy the first.
* **`N = 0`**, which has no components.
* **Reservations.** Each stack reserves 2 GB of address space by default
  ([command line](../command_line.md)), so an array of 1,000 owners with two
  arrays each reserves 4 TB. A limit on `N` should come from what this costs
  on the supported targets, and not from a number chosen in advance.

A resizable array of owners, or one whose length is known only at run time, is
not part of this. [owning_dynamic_data.md](owning_dynamic_data.md) discusses
that case, with a budget in place of a static count.

## Functions that return an owner

A function cannot return an owner. The pattern today is to declare the owner
and to pass it to a function that fills it in:

```goose
var parser = ParserState { .. };
load(parser, path);
```

An owning result, `var parser = load_parser(path);`, has to construct every
component directly on the stacks of the caller's variable. A result that holds
a single resizable array already works this way, with a destination and a
stack as hidden arguments ([implementation
§6.5](../implementation.md#65-destinations-and-in-place-construction)). An
owner would need one of these for each component. Copying a descriptor and
calling it a move is not an implementation of this: the callee's components
would be on stacks that its return releases.

A general copy, a move and an assignment of whole owners are separate
questions, and each needs a meaning first. A copy would copy every component,
except that relative links inside a component cannot be copied
([relative_references.md](relative_references.md), copies of whole regions). A
move needs the source to be unusable afterwards, which today only `linear`
values are. Assigning a fresh literal to a *global* owner, which empties all
of its arrays so that they can be rebuilt, is worked out in
[local_index_types.md](local_index_types.md) (emptying an array that nothing
names).

## Owner identity across calls

Inside one function, or where a call is inlined, the C code for `pool.items`
is that of an ordinary array variable. Across a call that is emitted, codegen
keeps the identity only for globals: a parameter to which every call passes
the same global owner uses that global's storage directly. For any other owner
the function receives the addresses of the components' headers and stacks as
separate arguments. It receives the address of the descriptor instead where
the reference is stored, returned, captured or passed to an entry point with a
fixed interface, and where the owner has many components.

A next step would give local owners what global ones have: a version of the
function for one particular local owner, so that the function uses its
components as it uses those of a global. That costs code size for each such
version, and the versions have to keep apart two parameters that may name the
same owner. No measurement asks for it yet: passing the components separately
made a few percent of difference on the pool benchmarks under TinyCC and none
under the other compilers, and what is left of the pools' overhead is
elsewhere ([above](#what-still-keeps-reusable-in-the-language)).

## Deeper component paths in types

A type can name a global array, or an array that is a direct field of a global
owner. A field one level further down is refused:

```text
in o.x.a: a named array component must be a direct field of a global root
owner
```

While owners cannot be nested this rarely matters, since a direct field covers
the pools. With nested owners the `docs.items` of the `App` example above is
two levels down, so the two should be done together. The other conditions
would stay: the path starts at a global `var`, crosses no reference and no
index, and ends at a grow-only array.

Types that name an array of a *local* owner are a different and much larger
question, held back in [local_index_types.md](local_index_types.md) (paths in
types).

## Protecting a library's bookkeeping

All fields of a struct can be read and written by any code. A pool's `items`
is meant for direct use, but its freelist is not, and a program that writes to
it breaks the pool:

```goose
p.free_slots.push(77);
p.alloc_index(2);        // aborts: index 77 out of bounds (length 1)
```

This does not break memory safety. The library's own accesses are checked, and
the span tree of `slice_pool` checks every node number it reads and aborts on
a damaged one. What breaks is the pool's logic: a slot handed out twice, or an
abort far from its cause. The tree's checks also cost a little, about 1.5% of
a resize-heavy loop under TinyCC, which a tree that only the library can write
would not have to pay.

A rule for this belongs to the language as a whole and not to root structs,
since any library struct has the same need. [ownership.md](ownership.md) (what
is left open) discusses one candidate: fields that can be written only by
functions declared with the struct.

## Other pool libraries

`slot_pool` and `slice_pool` have one policy each: reuse the slot freed last,
and use the first free run that is large enough. Because they are ordinary
library code, other policies can be other modules:

* **Occupancy.** A mark for each slot would let `free` abort on a double free,
  and would allow iterating over the live slots only. Today `items` holds
  freed slots with their last values, and `items.len` is the highest number
  of slots ever in use.
* **Generations.** A handle that carries the generation of its slot detects a
  stale use when it is resolved. It does not protect a plain reference that
  was taken from the slot, which stays type-safe and may read a different
  value (spec
  [§9.4](../goose_spec.md#94-type-safe-reuse-and-stale-references)).
  [slotmap](https://docs.rs/slotmap/latest/slotmap/) is a well-developed
  container of this kind in Rust, and [llm_frontier.md](llm_frontier.md)
  (pools) has a sketch for Goose.
* **Other placement policies** for runs, and other representations of the
  freelist.

[Linear handles](../reference.md#linear-handles) already cover part of the
first two, by making the compiler check that each slot is released exactly
once.

## Testing and measuring

Extensions of root structs change root sets, call summaries and codegen
together. The shapes to test each one with are:

* two components with the same element type, where one shrinks while a
  reference into the other is live;
* two parameters that are the same owner, an owner beside one of its arrays,
  and an owner beside the global it is;
* an owner reached through a reference that was stored in another owner, or
  that a call returned
  ([goose#618](https://github.com/aardappel/goose/issues/618) is an open bug
  of this kind);
* recursion, and exits by `break`, `continue` and nonlocal return while an
  owner is partly constructed;
* a block that grows an array of the owner it is being constructed into.

`test/compiler_roots.cpp` tests the laws of the root sets, and `test/codegen/`
has fixtures for the generated C of owners passed to calls.
`bench/root_structs.py` compares pushing through
an owner with pushing through separate array arguments. The pool benchmarks
([slot_pool.md](../../bench/slot_pool.md),
[slice_pool.md](../../bench/slice_pool.md),
[pool_workloads.md](../../bench/pool_workloads.md)) compare library and
builtin in small loops and in applications. Both sides of such a comparison
need the same reuse policy, or it measures the placement of the slots instead
of the access through an owner.

## What was considered and not chosen

* **Several resizable fields in an ordinary struct.** An ordinary struct is
  one contiguous value, so it has room for one resizable, at its end. Moving
  the other fields when one of them grows, or allocating them on a heap, would
  have changed what a struct is.
* **Inferring the property** from a second resizable field. Editing a field,
  or instantiating a generic with another type, would then change where a type
  may be placed and whether it can be copied. The word is part of the
  declaration, and an owner keeps its restrictions even with no resizable
  field.
* **Other spellings.** A keyword in place of `struct` would have hidden that
  fields, type arguments, defaults and functions work as they do for any
  struct. `local` would have been wrong for globals. `root` is a contextual
  modifier, so programs can still use the name.
* **Extending the builtin pools** in place of moving them to the library. Root
  structs are useful without pools, and what the pools needed besides them is
  of use to other libraries too: `range_index` for the position of a slice,
  `check_length` before a large allocation, and results that are constructed
  in the slot that receives them.
