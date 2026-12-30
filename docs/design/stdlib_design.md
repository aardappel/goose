# The standard library: principles and what comes next

<details>
<summary>Table of contents</summary>

- [1. What Goose has today](#1-what-goose-has-today)
- [2. Principles](#2-principles)
- [3. Conventions for new functions and modules](#3-conventions-for-new-functions-and-modules)
- [4. Containers](#4-containers)
- [5. Files, processes and time](#5-files-processes-and-time)
- [6. Speed: sorting input that is nearly in order](#6-speed-sorting-input-that-is-nearly-in-order)
- [7. What waits for the language](#7-what-waits-for-the-language)
- [8. Deliberately left out](#8-deliberately-left-out)
- [9. Considered and not chosen](#9-considered-and-not-chosen)

</details>

This document says where the standard library goes from here: what may still
be added, what is left out on purpose, and the rules by which both are judged.
The library itself is documented in [stdlib.md](../stdlib.md), which is its
reference, and written in readable Goose under `stdlib/`.

## 1. What Goose has today

The library is a set of modules that a program imports by name. `std` holds
functions over scalars, arrays and strings: searching, sorting, heaps,
hashing, random numbers, formatting and parsing. `dictionary`, `slot_pool` and
`slice_pool` are its containers; `vec`, `mat`, `quat` and `math` its
mathematics; `os`, `path` and `time` the machine around the program; `binary`,
`base64`, `csv`, `json` and `regex` the external formats; `exception` a
convention for errors that travel up the stack; and `ffi` the reading of
memory that C owns. `gfx`, `audio`, `ui` and `physics` are imported the same
way but live in packages of their own ([packages.md](packages.md), builds and
packages).

The library has few privileges. Apart from a few builtins (`print`, `str`,
`format`, `default<T>()` and the others of [spec
§12](../goose_spec.md#12-builtins-the-standard-library-and-what-v1-leaves-out)),
everything in it is ordinary Goose, or a C function declared with `extern fn`.
A program or a package can do what the library does, so leaving something out
does not make it impossible. What it has over them is that a check that fails
inside it is reported at the program's call ([spec
§9.3](../goose_spec.md#93-what-the-runtime-still-checks)), so a library
function needs no parameter for its caller's place.

## 2. Principles

**Functions over types.** The language has a family of array kinds, pools,
relative references and enums with payloads, all of which the program names
and lays out itself. The library works on those. A function takes a slice, or
a reference to whatever array the caller has, and returns a scalar, a
reference into its input, or a fresh array built at the caller's destination.
A new type is added only where the language has nothing to build the job on (a
hash table, a pool that reuses its slots) or where a type is the point (a
vector).

**One function per job, and only where it earns its place.** A function
belongs in the library when the hand-written version takes more than about
three lines or is easy to get wrong, as sorting, hashing, UTF-8, binary search
and calendar arithmetic are. There are no families of variants (`_if`,
`_reverse`, `_indices`). When in doubt it stays out: adding a function later
is easy, and removing one is not. A package can hold the larger version of a
module, as for file paths and dates.

**The library is read by the compiler in every program that imports it.** An
unused generic function is never instantiated, but its source is parsed each
time. This is a reason against large modules of rarely used code, and against
growing `std` in particular, which nearly every program imports.

**Goose first, C where it must be.** A function is written in Goose unless it
needs the operating system, libm, or an instruction that no Goose source
compiles to (`popcount`, the byte search with vector instructions). A builtin
is justified only by something the language cannot express, such as `print`
for values of any type. Speed alone moves a function's body to C behind the
same signature, and does not make it a builtin.

**Costs show.** The library uses no heap, since the language has none, and
makes no copy that the call does not show. The form of a function is chosen so
that the cheap call is the natural one to write.

**What travels with the compiler is small.** A layer that brings a large C
library, or adds a system library to every program, is a package. The
compiler's runtime grows by one function at a time, when a program needs it.

## 3. Conventions for new functions and modules

The conventions that a caller sees are listed at the start of
[stdlib.md](../stdlib.md): how arrays are passed, what a search returns, how
blocks and comparators work, which modules have a namespace. A new function
follows them. These further rules matter to someone who writes one:

* **Declare what is only read as `const`.** `xs: const T[:]` accepts read-only
  arrays, and a loop over its elements need not copy each one. A function that
  returns a reference into its input (`find`) takes `T[:]`, so that the caller
  can write through the result.
* **State preconditions with `requires`** where the caller can show them
  (`xs.len > 0` for `min`), so that a call that breaks one is refused while
  compiling and one that proves it costs nothing. Keep `assert` for a
  condition on a value of which a `checkfree` caller cannot be expected to
  prove anything, as `isqrt` does for a negative argument.
* **State what a result satisfies with `ensures`** where it is used as an
  index or a length (`-1 <= at && at < xs.len` for a search). The caller's
  bounds checks then go away.
* **Return a fresh array as `T[>..]`**, not `T[]`. It has no limit from the
  size of a length field, a caller often goes on growing or sorting it, and a
  `T[]` destination converts it.
* **Give a block a reference where changing the value makes sense**, as
  `dictionary`'s `each` does with the value (`F(key, &val)`), and say in the
  reference which arguments these are.
* **Do not annotate library functions `checkfree`.** The compiler works this
  out for each instance. `test/stdlib/stdlib_checkfree.goose` calls the
  functions that are meant to have no checks from a `checkfree` function, and
  a new one is added there.
* **Give an operation that depends on an integer's width one overload per
  width.** A `u8` widens equally well to `u32`, `i64` and `u64`, so two
  overloads that it reaches by widening are an ambiguous call. This is why
  `hash` has a line for each integer type.
* **Leave room for the program's own types.** `hash`, `compare` and `format`
  are meant to be extended with overloads, and a concrete overload is
  preferred over a generic one. A new container that needs an operation on its
  elements should use one of these, or take a block.
* **Declare effect-free C as `extern pure fn`**, which lets a `par for` body
  call it and the C compiler merge calls.
* **Name functions as the existing ones are named.** `each_*` runs a block
  over parts (`each_split`, `each_chunk`); `*_by` takes a block that computes
  a key; `*_at` changes an array at an index, which keeps `insert` and
  `remove` free for `dictionary`, where a generic version of the same name
  would be ambiguous; `format_*` appends text to a builder and `parse_*` is
  its inverse; `write_*` writes to a file, a stream, or an external format
  being built. Types are lower case, like the builtin ones.
* **Give a new module a namespace of its own.** Only `std`, the containers,
  the math modules and `os` declare global names. Helpers that no program
  should call go in a second namespace, `<module>_detail`, since there are no
  private names ([namespaces.md](namespaces.md), privacy).
* **Rename by deprecating.** The old name stays for a while as a `deprecated
  "use copy_from" fn` that does the same.
* **Refuse linear elements where they cannot work**, with `const assert
  !holds_linear<T>`, so that the message names the operation and not a line of
  its body.

A module's reference goes in `docs/stdlib.md`, whose examples
`scripts/check_doc_examples.py` compiles, and its tests in `test/stdlib/`, a
file for what works and one more for each abort.

## 4. Containers

`root struct` ([spec
§3.4](../goose_spec.md#34-placement-rules-what-may-contain-what)) lets one
declaration own several arrays that grow independently. The two pools are
built on it, and it makes containers possible that used to need two variables
from the program.

**An owner for string keys.** A `dictionary<u8[:], V>` keys on slices of text
that something else has to keep alive. When the text is a buffer that is
reused, such as a line read from standard input, the program needs a second
array for the keys it wants to keep, and has to copy each new key there
exactly once. The alternative, a fixed key such as `u8[..16]`, limits the
length: `samples/17_calc.goose` does this and reports "name too long" for a
longer variable name. A root struct can own the text and the table. The
candidate is an interner, which gives each distinct string a small number: it
copies a string the first time, answers with the same number after that, and
gives the text back for a number. The array of text only grows, so views of it
stay valid. What to decide is whether the interner is the only container, with
a program keeping its values in an array by number, or whether an owning
dictionary with arbitrary values is worth having beside it.

**A double-ended queue.** A queue written by hand as a growing array with a
read position keeps every entry it ever held, as the breadth-first searches in
`bench/kostya` do. A ring over one grow-shrink array takes space for the
largest number of entries at one time. The wrap-around, and moving the wrapped
part when the array grows, are easy to get wrong, which is the test for being
in the library. It needs both ends to push and pop, an index from the front,
and a view of the contents, which is two slices because the ring wraps. The
view is invalidated by any change, which the checker enforces for a shrink but
not for an overwrite of a reused slot, so the documentation has to say it.
Elements are fixed-size and copyable. Elements that hold linear values would
need the block forms that the pools use for them.

**A set.** `dictionary<K, bool>` serves as one, at a cost of one byte per
slot. A `set<K>` that is only a name for it needs a generic type alias, which
does not parse today (`type set<K> = dictionary<K, bool>;` is refused at the
`<`). Saving the byte needs a value type of size zero, and an empty struct
takes one byte. Neither is worth a second implementation of the table.

Containers of containers, such as an array of dictionaries, wait for nested
and repeated root owners ([root_structs.md](root_structs.md), what a root
owner may hold).

## 5. Files, processes and time

`os` grows when a program needs an operation, one function at a time, over a
small C function in `src/runtime/runtime_os.h`. Wanted, or known to be
missing:

* **A directory listing that says what each entry is.** `list_dir` appends
  names separated by newlines, so a program that walks a tree asks the system
  again about every entry with `is_dir`. On Windows this dominates such a
  walk: a tree of 4589 files took 300 to 360 ms, and 15 to 17 ms with the kind
  returned by the listing, where the system already has it. The result should
  be an array of a struct with the size (-1 for a directory) and the name,
  inline as `name: u8[varint]`, which also ends the need to split at newlines
  and to leave out names that contain one. How a link is reported is open.
  Following it can send a tree walk around a cycle, and a separate value for
  it is a case that every caller has to handle.
* **Paths as keys.** A program that keeps a table of files needs one spelling
  per file: whether a path is absolute, and a path with `.`, `..` and doubled
  separators resolved (issue 596). `path::join` leaves the bytes of both parts
  alone and must stay that way, because `a/link/../b` is not `a/b` when `link`
  is a symbolic link. So normalizing is a separate function, which works on
  the text only and says so. It has to keep the two separators that start a
  Windows network path.
* **A file as memory, without reading it.** `read_file` followed by
  `from_bytes` holds the data twice (issue 221). A mapping of the file as a
  `const u8[:]` that ends with its scope, and a verified view of it, would
  hold it once. The view is the larger part of the work
  ([serialization.md](serialization.md), images of relative references); the
  mapping needs an owner that unmaps at scope exit
  ([scope_exit_cleanup.md](scope_exit_cleanup.md), `defer` and destructors).
* **Starting other programs.** There is nothing for it. The shapes that an
  `extern fn` can take suffice for a call that runs a program to its end and
  appends its output to a builder. Talking to a running one needs handles,
  which linear values can make safe ([ownership.md](ownership.md), linear
  values).
* **Fractions of a second and days of the week.** `time` writes and reads RFC
  3339 text in whole seconds, while `time_ns()` gives nanoseconds. A pair of
  functions for nanoseconds would close that. The day of the week is one line,
  but which day is 0 is easy to get wrong.
* **Local time and named time zones** need the system's zone data. The C
  library has it in a form that differs per platform. Whether to use what C
  has, with its oddities, or to have a cleaner interface of its own is open.
  The calendar functions that need no such data are in Goose in the `time`
  module.

**Networking** is not planned for the library itself for now. Several HTTP and
TLS packages exist, some over OpenSSL and some in plain Goose. Coroutines
([coroutines.md](coroutines.md), stackless coroutines) may change what a good
interface for sockets looks like, so choosing one now would fix the wrong one.
Sockets as part of the runtime were tried and turned down: the runtime then
needs a further system library on Windows, whether a program uses sockets or
not, and a worker waiting in `accept` could not be stopped. What a program
needs to talk to a network will be a package that it opts into, so that others
do not carry it.

## 6. Speed: sorting input that is nearly in order

`sort` is a quicksort that partitions without branching on the comparisons,
which makes random input fast. Input that is already in order takes one pass.
But input that is in order except for a few elements takes about two thirds of
the time of random input: with 200,000 `i64`s, 20 pairs of which were
exchanged, 2.2 ms against 3.4 ms, where sorted input takes 0.07 ms. The
partition loop swaps every element, which rotates each side of the range by
one, so the rounds below the first see no order to exploit. A partition that
scans from both ends, which `sort` used before, took half the time on such
input and more than three times as long on random input.

`stable_sort` finds the runs in its input and suits this case, at the price of
a temporary array. For `sort`, the open question is how to notice such input
without slowing the common case. pdqsort, on which it is modelled, looks at
whether a partition moved anything, which a loop that swaps every element
cannot report. Any change has to be measured on random input, on small arrays,
and with comparators that load what they compare.
`test/stdlib/stdlib_sort.goose` holds an adversarial input for the bound on
the worst case.

## 7. What waits for the language

* **Elementwise `min`, `max` and `abs` for vectors.** Arithmetic on `vec3<T>`
  is elementwise in the language, and a program that clamps a box or a color
  wants these too. A generic `min<T>(a: vec3<T>, b: vec3<T>)` is ambiguous
  with `std`'s `min<T>(a: T, b: T)`, since both are generic. An overload for a
  concrete type (`min(a: float3, b: float3)`) is preferred and works, so the
  choice is between a line for each of the nine aliases and a rule that
  prefers the more specific of two generic functions, which would affect every
  overload set.
* **Changing a value through a call.** `d.get_or_insert(k, 0) += 1` is
  refused, because a call's result is not a location that can be assigned.
  `dictionary` has `update` with a block for this, or a program binds the
  result first, `let c: i64& = d.get_or_insert(k, 0);`.
* **Errors.** Functions that can fail return a trailing `bool`, and
  `exception` builds on `return from` for errors that cross several calls.
  Whether the language gets a shorter form for passing an error on is item 2
  of [Appendix B](../goose_spec.md#appendix-b-todo--open-items); if it does,
  the library's results should fit it.
* **Moving an array.** Storing a finished local array in a longer-lived place
  copies it. A move operation (item 3 of Appendix B) would first be of use in
  functions that build a result and then replace an argument with it.
* **Threads.** `thread_spawn` takes no function value, so a library cannot run
  a program's block on a worker of its own. A loop over an array needs no
  library function, since `par for` is part of the language. Queue fairness,
  waiting on several queues and state that belongs to a worker are item 9 of
  Appendix B, and threads under other threads are in
  [child_threads.md](child_threads.md) (nested parallelism).

## 8. Deliberately left out

These come up when one compares the library with others. Each is a short loop
or a call that exists:

| Not there | Instead |
|---|---|
| `zip`, `map2` | `for i in min(a.len, b.len) { … a[i] … b[i] … }`; without tuples there is nothing for `zip` to return |
| `enumerate`, a reversed copy | `for x, i in xs`; `each_rev` |
| `reduce` without a start value | `fold(xs[1..], xs[0]) { … }` |
| `product`, `average` | a `fold`; `sum` and a division |
| `first` | `xs[0]`; `last` exists because `xs[xs.len - 1]` is easy to get wrong by one |
| `flatten`, `partition`, `filter_indices`, `find_or_push`, `insert_ordered` | `filter`, `lower_bound` or `insert_at` and a line |
| `keys`, `values` | `each` and a push |
| a string from many pieces, `repeat`, padding | `str(a, b, c)`, `push_n`, the width of `format_int` |
| `lines` | `each_split(s, '\n')`, and `trim` for a `\r` |
| lengthening constructors, `vec3(v, z)` | `vec3 { v.x, v.y, z }`, as short, and no function named like a type |
| insertion order in `dictionary` | values in an array of the program's, with their indices in the dictionary |

Formats for one ecosystem, cryptography, compression and network protocols are
for packages. So is the larger version of a small module, such as a complete
set of path or date functions.

## 9. Considered and not chosen

* **Iterators, `Option` and `Result`**, as in Rust and C++. Blocks compile to
  loops, `T?` is an optional reference into the input, and several results
  with a trailing `bool` cover the rest. No wrapper types are needed.
* **Broad builtins** such as Lobster's `tokenize` and `concat_string`. The
  library takes its shape from Lobster (functions with blocks, `it`, `find` /
  `filter` / `fold` / `map`), with smaller functions that combine.
* **Marking mutation at the call site.** An explicit `&` on every argument
  passed by reference was the first design. `f(arr)` without it then copied
  the array silently, and `x.f()` had no place for the mark. A marker on the
  function, for a receiver passed by reference, was dropped as well, because
  the copy came back wherever someone forgot it. The language passes by size
  class instead ([spec
  §4.1](../goose_spec.md#41-everything-is-a-value-passing-by-size-class)). The
  price is that a call does not show whether `f(v)` writes the fixed-size `v`;
  it can only do so for a `var`, since a `let` cannot be written through a
  reference.
* **Sockets in the runtime** (§5).
