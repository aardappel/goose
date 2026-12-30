# Index types: emptying, workers, and arrays that are not global

<details>
<summary>Table of contents</summary>

- [1. The question and a short answer](#1-the-question-and-a-short-answer)
- [2. What works with a global](#2-what-works-with-a-global)
- [3. What is left, measured](#3-what-is-left-measured)
- [4. Emptying an array that a type names](#4-emptying-an-array-that-a-type-names)
  - [4.1 The rule](#41-the-rule)
  - [4.2 Links, facts and loops](#42-links-facts-and-loops)
  - [4.3 Details](#43-details)
- [5. A root global in a worker](#5-a-root-global-in-a-worker)
- [6. Paths in types, held back](#6-paths-in-types-held-back)
  - [6.1 What may be named](#61-what-may-be-named)
  - [6.2 Identity](#62-identity)
  - [6.3 Calls, results and recursion](#63-calls-results-and-recursion)
  - [6.4 Shrinking](#64-shrinking)
  - [6.5 Cost, and what would justify it](#65-cost-and-what-would-justify-it)
  - [6.6 Other ways to say which array](#66-other-ways-to-say-which-array)
- [7. Pointers that name their pool](#7-pointers-that-name-their-pool)
- [8. Testing](#8-testing)
- [9. Open questions](#9-open-questions)
- [References](#references)

</details>

An index type `u32 in nodes` names a global array, and that array never
shrinks ([spec §3.11](../goose_spec.md#311-index-and-bound-types)). This
document is about the programs that this leaves out: one that builds its data
again, one that gives each worker its own, and one whose arrays belong to a
local or a parameter. What else could be added to index types is in
[index_types.md](index_types.md) (extending index types and `checkfree`).

## 1. The question and a short answer

The type is worth having because a value of it is below its array's length
*wherever it is read*, out of a field or an element, long after the check.
So the type has to say which array, in every place such a value can be. For a
global the array is part of the type's name and nothing else has to be
tracked. For a field of a struct the declaration has no instance to name:

<!-- fragment -->
```goose
// Not Goose today.
root struct Graph { nodes: Node[>..] = [], edges: (u32 in nodes)[>..] = [] }

fn degree(g: Graph&, n: u32 in g.nodes) -> i64 { .. }

fn main() {
    var a = Graph { .. };
    var b = Graph { .. };
    b.degree(a.edges[0]);       // must be an error, or a checked access
}
```

A clause `requires n < g.nodes.len` covers `n` as a *parameter*, and the
bounds pass covers a local integer. Neither covers storage: a clause cannot
carry an id that was read out of `g.edges`. The question is only about ids
that are stored.

| Who | Today | What closes it | Lines |
|---|---|---|---:|
| A library that stores ids, or a fixed number of contexts at once | works: generic over the id type, one global for each ([section 2](#2-what-works-with-a-global)) | | |
| Contexts one after another | impossible: a named array never shrinks | emptying an owner whose ids are all inside it ([section 4](#4-emptying-an-array-that-a-type-names)) | 400 |
| A context per worker | impossible: a worker may not use a root global | copying its arrays at the spawn, as for other globals ([section 5](#5-a-root-global-in-a-worker)) | 250 |
| An owner that is a local, or any number of owners in one thread | plain integers, checked | paths in types ([section 6](#6-paths-in-types-held-back)) | 1,500-2,500 |

The line counts are estimates. The recommendation is to build the second and
third row, in that order and each when a program wants it, and to **hold back
the last**. It would reach at most 77 of the index checks that the programs of
the repository keep, and of ten timed runs of those programs one got more
than 6% faster without the checks. That one loses the same checks to a global
graph with the types there are ([section 3](#3-what-is-left-measured)).
Section 6 works the design out far enough to be picked up when a program needs
it.

## 2. What works with a global

A library cannot name its user's global, but its user can, and a type argument
carries the name in. The reference shows the idiom
([a library whose ids need no
checks](../reference.md#a-library-whose-ids-need-no-checks)):
`var a = Graph<u32 in a.nodes> { .. };` may name itself, two globals have ids
of two types, and passing one an id of the other is an error. The same way,
the program's own structs hold ids (`struct Job { at: u32 in a.nodes }`), and a
type argument gives the library links between the owner's arrays
(`Edge<Node&<u32 in a.nodes>>`). With plain integers for the ids the same
source works on a local owner, with its checks.

The library's functions need not be inlined for this. The bounds pass finds
that a reference parameter is always one named global, by a meet over every
binding of it in the program
([implementation §5.11](../implementation.md#511-verification)). It gives up
where one body serves two globals of *one* type, which the idiom avoids since
the ids tell the owners' types apart.

Where the idiom chafes:

* **An id and an optional id are two parameters**, `Graph<I, O>`. `I?` means
  an optional reference to an `I`, so `O` cannot be derived from `I`. The error
  for writing `next: I?` in the library speaks of a reference that does not
  outlive its destination, which says nothing to someone who meant `in?`.
* **`resize` is refused on a named array** even where it only grows. The array
  is filled by pushes instead.
* **`dictionary<K, Id>` does not compile**, since an unused slot needs a
  default. `dictionary<K, u32 in? a.nodes>` has one.

## 3. What is left, measured

**Sites.** The 125 programs of `bench/` and `samples/` that
`goose check --claims-json` reports on keep 629 index checks, those in the
library not counted. By where the array is:

| The array is | kept | share |
|---|---:|---:|
| a local | 244 | 39% |
| a parameter | 115 | 18% |
| a global | 108 | 17% |
| a field of a parameter | 63 | 10% |
| a field of a local | 47 | 7% |
| a field of a global | 39 | 6% |
| an element of a local or a parameter | 13 | 2% |

Those whose array is not global were read one by one (when there were 645 in
all). In 77 of them the index is an id that was stored or handed over. The
rest are computed: a counter, a cursor, a coordinate, a hash. The 77 are in 12
programs: `sudoku` (25), `graph_path` (16), `bedcov` (9), the maze sample (9),
`bwt` (6), and seven with four or fewer. Another 88 index a *global* with an
id that was read, passed or returned as a plain integer. Those need no new
feature where the array never shrinks, and there are more of them.

**Time.** The programs that hold most of the 77, built by clang-cl 22 at
`-O3` from Goose's C, with those checks deleted from the C and with every
index check deleted. This bounds what any design could give:

| Program | stored-id checks off | all index checks off |
|---|---:|---:|
| Graph::AStar | -15% | -15% |
| Graph::BFS | -3 to -6% | -2 to -5% |
| Graph::DFS | -5 to -6% | -2 to -3% |
| Maze::BFS, Maze::AStar | 0 to -3% | +2 to -4% |
| Compress::BWTEncode, BWTDecode | -1 to -2% | -4% |
| sudoku | -3% | -4% |
| bedcov | +1% | +1% |
| Binarytrees::Arena | +1% | -1% |

The graph and maze rows are the best and the median of seven interleaved
rounds, pinned; the others the best of four, unpinned. Differences below about
4% are within what file placement does to these programs: removing more checks
is slower than removing fewer in several rows. The A\* row is well outside it,
by the best and by the median, in both builds.

**The one that gains is reachable now.** A small A\* over a graph in a global
root, with `score` a local array sized from it and a heap of
`Entry { f, at: Vertex }`, keeps 2 of its 17 checks. Both are of an offset
array with one more element than there are vertices, and go once the program's
guard on it is written over a local. In the generic form, called for two
graphs, none of its 19 checks stays either.

So the case for a local form is not speed. It is that a program should not
have to be arranged around a global to say something true about its data.

## 4. Emptying an array that a type names

An array that an index type names never shrinks, anywhere. That is stronger
than needed. What must not happen is that a value of the type, or a fact taken
from one, is *used* after its array lost the element. The types say where such
values can be, with no analysis of what was stored.

This is what a graph rebuilt in phases needs, a compiler that compiles two
inputs in one process, or a level that is loaded after another.
`goose_in_goose` compiled twice in one process until its tables became the
fields of one global owner, and cannot now.

### 4.1 The rule

> An array may be emptied where nothing that could be read later has a type
> that names it, or that leads through links to a value whose type does,
> but for what the same operation empties.

Two operations empty. `clear` empties one array. Assigning a whole new value
to a global root owner, `ctx = Context { .. };`, is an error for every owner
today; it would empty every array the owner has and initialize its fields as
the declaration did. The second is the one a context needs, since a context's
arrays name each other. A partial shrink (`pop`, `resize`) stays an error: the
elements that remain may hold an id of one that went.

Where a value of such a type can be, and what decides:

| It is in | Rule |
|---|---|
| a field or element of what is emptied | gone with it, unless a link reaches it: next row |
| an element that was removed, now or by an earlier `clear`, which a link outside still points at | an error, naming what holds the link |
| another field of the owner, for a `clear` | an error, naming the field |
| a global outside the owner, whatever it holds now | an error, naming the global: move it into the owner |
| a local or parameter of any function active at that point | an error if it may be used later, as for a reference into the array (spec §5.1) |
| an operand already evaluated in the same statement, `f(id, reset())` | the same |
| the range or count of a loop around it, `for k in lo..hi` or `for i in n`, whose binder is an index because the ends or the count are bounds | an error if the loop may go round again: the next `k` is made from the old range |
| the value a `return` made, for a `defer` that empties | the same as an operand |
| a variable that a nested function or block reads | the same, by the scan that references get |
| a coroutine's frame | by the frame's type, wherever the frame is stored |
| a queue, a spawn's arguments | cannot be there now (spec §3.11) |
| bytes written by `to_bytes` | verified against the length when they are read back |

### 4.2 Links, facts and loops

Most of the table is the scan that a shrink already runs for references, asked
about one more kind of type. Three parts are not. Each was found by a program
that read removed slots without a check, once the error of today was switched
off in a trial build.

*Links.* A link to a removed element is legal today and reads the slot's old
value (spec §5.1, §9.4), and that value may be an id:

<!-- fragment -->
```goose
struct Item { at: u32 in ctx.nodes }
struct Head { it: Item&<u32 in ctx.items> }     // a link, and no index
var heads: Head[>..] = [];                      // outside the owner

ctx.items.clear();                       // legal today: only links name it
ctx.nodes.clear();                       // an error today
ctx.nodes[heads[0].it.at].v              // would be proven, and wrong
```

So the question asked of a type is whether it reaches an index type of the
array through any chain of fields, elements and links, self-relative ones
included. For a whole owner the simple form is enough: nothing outside may
name any of its arrays, by an index or by a link.

*Facts.* The bounds pass knows of an id `i` that `i < nodes.len`, whatever
`nodes.len` is by then, and it gets there through anything it can relate to
`i`. After `let j: i64 = i;` and an emptying, `i` is dead and `j` is a plain
integer that no rule on types stops, yet `nodes[j]` is proven through
`j == i`, and so is `j as (u32 in nodes)`, which puts a wrong id back into
storage. The pass has to end what it says of every id of an emptied array,
variables and unnamed values alike, and a call has to report which arrays its
callee may empty. A new generation of the length, which is what `clear` opens
for other arrays, does not do that, because an index type's bound is stated
against the current one.

*Loops.* No variable holds a loop's range or count, so a scan of variables
misses it.

### 4.3 Details

The initializers of the new value may not read the owner, which is half
emptied while they run; the first version could allow the declaration's
defaults only. An owner that holds `linear` values cannot be emptied, as an
array of them cannot be cleared today.

## 5. A root global in a worker

A worker's program has its own copy of every global it uses, taken at the
spawn ([spec §11.2](../goose_spec.md#112-concurrency)). Plain global arrays
with index types among them work: the copy has the same lengths, so an id in
it is as good as it was. A root global is refused, because an owner has no
single image to copy. So a program that wants its context in worker threads,
one file to each, has to give up either the owner or the types.

Copy the components one by one, as if each were a global of its own, with all
of them taken at the same spawn. The conditions are those of any global: a
component that holds plain references makes the owner uncopyable, and so does
one that holds `linear` values. This is the worker snapshot of
[root_structs.md](root_structs.md) (state with independent storage), for
globals only. An owner passed as an argument stays an error.

With section 4 it also covers *any number* of contexts, one to a worker: the
worker empties its copy and builds its own.

## 6. Paths in types, held back

A type that names an array by a path from a variable in scope, `u32 in
g.nodes` for a parameter or a local `g`, is a *path-dependent type*. Scala
calls it that: a `Node` class inside a `Graph` class is a different type for
each graph, written `graph1.Node`, and the path must be stable, a `val` and
not a `var` [[scala-inner]]. It fits Goose better than most languages, because
a reference parameter that is not declared `var` cannot be rebound, so it is a
stable path already, and because functions are already specialized by which of
their references share a root.

### 6.1 What may be named

`uN in p`, where `p` is a variable and at most one field, and the variable is

* a global, as today;
* a local that owns a grow-only array or a root struct;
* a parameter that is a reference to one, or a `let` bound to such a
  reference. A `var` one may be rebound, parameter or local, so it is no
  name;
* in a `root struct` declaration, nothing: `in nodes` names the sibling field
  `nodes` of the same owner. A global `nodes` that this would hide is an
  error, since today it means the global.

A parameter's type may name a parameter before it, as in
`fn degree(g: Graph&, n: u32 in g.nodes)`.

A struct declaration outside the owner still has nothing to name, and takes a
type parameter: `struct Entry<V> { cost: i32, at: V }`, used as
`Entry<u32 in g.nodes>`. That is no worse than today's idiom for a heap entry
and much worse for a context: `goose_in_goose` has nine kinds of id and ten of
bound, and most of its element types mention several. A name for the owner's
*type*, `u32 in Graph.nodes`, could be let into struct declarations to mean
"of the owner this value is of", making the struct generic over the owner as a
struct with reference fields is over their roots
([spec §9.2](../goose_spec.md#92-roots-and-the-depth-check)). It would come
second, and it is where most of the need in contexts is.

### 6.2 Identity

The array in the type is a component: a variable, or a parameter's root class,
and a field. This is what the checker uses for storage already.

* A reference with one exact root *is* that root. `let h: Graph& = g;` makes
  `h.nodes` and `g.nodes` one array and one type.
* A reference with several, `let g: Graph& = if c { a } else { b };`, is an
  array known by that name only. An id made through `g` is good for `g` and
  not for `a`. Nothing needs to be exact for this to be sound, since `g`
  refers to one owner for as long as it can be named.
* Reading `g.edges[i]` gives `u32 in g.nodes`: the sibling's name is replaced
  by the owner it was read through. Storing asks for the same.

A type cannot be written where its variable is not in scope, which does the
work of the outlives rule: `var last = ..` outside a loop cannot have the type
of an array declared inside it, and an owner declared in a loop's body is a
new one each time around with nothing left of the last.

### 6.3 Calls, results and recursion

*A callee does not see its caller's names.* `heap_push(open, Entry { .. })`
passes `Entry<u32 in g.nodes>[>..<]&` and does not pass `g`. The callee's type
argument must name an array without a variable for it. As references' roots
become numbered classes, so would the arrays that argument types mention,
whether or not a parameter is rooted in them. The number is part of the key
and the caller's variable is not, so callers that pass the same pattern share
a body.

*Recursion* adds little. A function in a cycle may not have a growable array
of its own in scope at a call into the cycle
([spec §7.8](../goose_spec.md#78-recursion)), so the arrays that its types
name come from outside it, and a back edge must pass each as the entry call
did, which is the rule pools have.

*A result* that names a parameter's array is the caller's array after the
call. One that names the callee's own local is an error where the type is
written. Where the result's type is inferred it could decay to the plain
integer, which would be quiet, or be the same error, which is better.

*Joins.* `if c { i } else { j }` with ids of two arrays is a plain integer, as
today.

*Generated code.* The type is erased, so `Entry<u32 in a.nodes>` and
`Entry<u32 in b.nodes>` should be one C struct, and functions that differ in
nothing else one C function. The pass that merges identical functions compares
C types, so the erasure has to come before it. Today a type is numbered into
its C name because a `from_bytes` verifier differs.

### 6.4 Shrinking

A local array that a type names may not shrink while the name is in scope,
with section 4's exception. For a parameter that is the callee's activation:
the caller may clear `parent` between two calls of `search(parent)`. A name
with several roots holds for every array it may stand for: with
`let g: Graph& = if c { a } else { b };` and an id of `g.nodes` about, neither
`a.nodes` nor `b.nodes` may shrink, though no type names them. An array that a
sibling field names may be emptied with its owner only, in every instance,
since any owner of the type may be the one.

### 6.5 Cost, and what would justify it

The array in an index type is a pointer to a global's record, compared by
address in the checker, the bounds pass and the code generator. Here it becomes
something that is substituted: at a field access, at a call, at a return, in
unification, in the specialization key, in the text of types in errors, in the
dump and in the language server. For scale: index types were 685 lines, their
optional form 307, `linear` about 1,850, and `requires` took three to four
times its estimate. 1,500 to 2,500 lines is meant with that in mind. Longer
compile times are likely where a program has several owners of one type, which
now share specializations.

Any of these would justify it:

* a library whose users want a *local* owner and whose checks show up in a
  profile;
* a program with an unknown number of owners in one thread, such as an
  editor's documents, each with its own ids;
* `linear` handles into local pools, if the release check
  ([section 7](#7-pointers-that-name-their-pool)) shows up.

### 6.6 Other ways to say which array

| | An id knows its array by | Two at once | Any number | One after another | An id in a struct | New concept | Size |
|---|---|---|---|---|---|---|---:|
| A | the global's name, in a type argument (today) | yes | no | with section 4 | a type parameter | none | built |
| B | a path from a variable in scope, `u32 in g.nodes` | yes | yes | yes | a type parameter, or a sibling field's name | types that name locals | 1,500-2,500 |
| C | its owner's *type*, one instance live at a time | no | no | yes | written as is | an instance rule over the call graph | 400 |
| D | provenance on the value, as a reference's root | yes | yes | yes | written as is; structs are generic over it implicitly | integers with lifetimes | 2,000 or more |
| E | nothing written: the compiler infers that every store into an array was an index of another | yes | yes | yes | written as is | none | about 500 |
| F | an instance number in the value, compared at each use | yes | yes | yes | written as is | none | a library |

**C** reads well in declarations: `struct Edge { to: u32 in Graph.nodes }`.
Its rule can be checked without running anything, since the call graph is
known: no function that declares a `Graph` may be reached while a `Graph`, or
a variable whose type mentions one, is in scope. Cranelift's `PrimaryMap`
documents the same condition as advice, one map for each kind of key
[[cranelift]]. But it buys only what emptying a global buys, and gives up two
graphs at once, which a library cannot give up for its users.

**D** would reuse the reference machinery, and that is the argument against it.
A reference read out of a container has *candidates*, and is inexact where
there are several ([spec §9.5](../goose_spec.md#95-writability)). For a
reference that costs precision in a lifetime check. For an index it costs the
proof, silently, and which programs lose it depends on what else is in scope.
Everything that handles a plain integer today, from arithmetic to `simd for`,
would have to say what it does with a rooted one. Rust reaches the same
guarantee by a brand carried in an invariant lifetime, in the `indexing` crate
[[indexing]] and in GhostCell [[ghostcell]], and shows the practical limit: a
brand lives in the closure or scope that made it, so storing a branded value in
a long-lived struct is awkward. Stored ids are the whole of our question.

**E** needs no syntax and suits a local array of ids that lives as long as one
call: a queue, a permutation, a parent array. It says nothing in a signature,
so it adds a proof and no claim, and a store added anywhere in the program can
take the proof away. A form of it was built once, for local integer arrays, in
493 lines. It proved 6 of the 10 checks left in `graph_csr` and 3 of the 4 in
`graph`, changed no timing, and was dropped
([bench/adoption.md](../../bench/adoption.md)). It is a question for the bounds
pass and not for the type system, and could come before or after anything here.

**F** exchanges a bounds check for another check. It finds a mistake the bounds
check misses, an id used on the wrong owner, which is worth having in a debug
build and does not need the compiler.

Two more that were looked at. A name bound by a quantifier over the function
that receives the array (Haskell's *Ghosts of Departed Proofs* [[gdp]]) is A
with the name invented by the callee, and has Rust's limit. Indices as
dependent types, `int(i)` with `i < n` (Dependent ML [[dml]]), name the
*length* and not the array, which suits fixed sizes; Goose's arrays grow, and
naming the array is what lets an id survive a `push`.

## 7. Pointers that name their pool

A `linear T&` handle that was stored in a field no longer names its pool to
the checker, so `release` checks as it runs that the handle is a slot of this
pool. A pointer with a link's static identity, `T& in pool.items`, would not
need the check. For a *global* pool that waits on nothing in this document: it
is a type that names a global, and a library's struct can take it as an
argument. For a local pool it is section 6, or the check that is there now.
The handles themselves are the subject of [ownership.md](ownership.md)
(linear values).

Relative links need less. A self-relative `Node&<u32>` stays inside its array
and needs no name, so it works in a local one. What that leaves is a link from
one array of an owner to another. In a library a type argument carries it, as
it does an id, and section 5 applies to `in pool` links as it does to ids.
Section 4 has less to give them, since a link has no bounds check and an array
that only links name may be cleared today: a stale link reads an old value of
the right type. Section 4 must not take that away. Links matter to it as a way
to reach an id.

## 8. Testing

* *Emptying*: a rejection fixture for each row of its table, the plain copy of
  an id used after an emptying in the same function and across a call, whose
  check must stay, and a program that compiles two inputs one after another in
  one process. A generator that empties an owner at random points of random
  programs, with every index check kept and compared, finds what the table
  forgot. `bench/bce_fuzz.py` indexes with ids of two owners already.
* *Workers*: `test/threads/thread_globals.goose` and
  `index_type_global_snapshot.goose` with a root owner; a worker that spawns a
  worker; an id made before the spawn and used after it on both sides, while
  both owners grow.

## 9. Open questions

* **Deriving the optional id.** `I in?`, or a rule that `I?` with an index
  type for `I` is its optional form. The second reads as people write it, and
  changes what a generic `T?` means for one kind of `T`.
* **`resize` that grows.** A named array could take `resize(n, v)` with a
  check that `n` is not below the length. It would make a shrink an abort where
  it is an error now.
* **Contents of local arrays** (E in [section
  6.6](#66-other-ways-to-say-which-array)): how many of the kept checks use an
  index read out of an array whose every store is provably in range. Nobody
  has counted, beyond the two graph benchmarks.

## References

* The Scala documentation, *Inner classes*: a class inside a class is a type
  of its own for each outer object [[scala-inner]].
* The `indexing` crate: containers, indices and ranges branded by an invariant
  lifetime, for unchecked access [[indexing]].
* Yanovski, Dang, Jung and Dreyer, *GhostCell: separating permissions from
  data in Rust*, ICFP 2021 [[ghostcell]].
* Noonan, *Ghosts of departed proofs*, Haskell Symposium 2018 [[gdp]].
* Xi and Pfenning, *Eliminating array bound checking through dependent types*,
  PLDI 1998 [[dml]].
* `cranelift-entity`: ids typed by what they index, and not by which map
  [[cranelift]].

[scala-inner]: https://docs.scala-lang.org/tour/inner-classes.html "Tour of Scala: inner classes"
[indexing]: https://docs.rs/indexing "The indexing crate"
[ghostcell]: https://plv.mpi-sws.org/rustbelt/ghostcell/ "GhostCell"
[gdp]: https://icfp18.sigplan.org/event/haskellsymp-2018-papers-ghosts-of-departed-proofs-functional-pearl- "Ghosts of departed proofs"
[dml]: https://doi.org/10.1145/277652.277732 "Xi and Pfenning, PLDI 1998"
[cranelift]: https://docs.rs/cranelift-entity "cranelift-entity"
