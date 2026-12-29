# Relative references: what is still open

<details>
<summary>Table of contents</summary>

- [What Goose has today](#what-goose-has-today)
- [Copying whole regions](#copying-whole-regions)
- [Recognizing a global pool through a parameter](#recognizing-a-global-pool-through-a-parameter)
- [Images of pool-relative structures](#images-of-pool-relative-structures)
- [Pools that are not global](#pools-that-are-not-global)
- [What was considered and not chosen](#what-was-considered-and-not-chosen)

</details>

A relative reference is a reference stored as a narrow offset, so that a link
takes one to eight bytes instead of a pointer's eight. Goose has two forms,
specified in [spec §3.9](../goose_spec.md#39-relative-references) and
described for users in the
[reference](../reference.md#11-relative-references). This note is about what
programs that use them still cannot do.

## What Goose has today

**Self-relative**, `Node&<u32>`: the distance from the field's own address to
the target. The checker requires both ends to lie in the same root. A
structure linked this way is position independent, since both ends move
together. The width bounds the *distance* of a link, so a `u16` link works in
an array of any size as long as its ends are near each other. A load needs
nothing but the field's address.

**Pool-relative**, `Node&<u32 in pool>`: the offset from the start of a global
grow-only array, or of such an array in a global root struct. Any array or
variable can hold a link into the pool. The width bounds the *pool*. The value
is in effect an index, so converting between a link and an index is cheap, and
`pool.index_of(r)` turns a reference back into the index.

Which one to use follows from the structure. Self-relative is the default, and
suits trees that are built once and walked, arrays that are local, and
anything that is saved. Pool-relative suits a structure in a global array that
is relinked all the time, and tables beside an array that point into it. The
measurements behind this are in [bench/adoption.md](../../bench/adoption.md)
(section 3.1) and [bench/notes.md](../../bench/notes.md).

Two rules decide what the extensions below can do:

* The checker knows a link's target region from the *root* of a reference. A
  store needs an exact root, and an unknown one is refused, not checked at run
  time.
* A copy of a value that holds self-relative links is an error, whatever the
  value is:

```text
copying a value of type Node[>..], which contains self-relative references, is
not supported; construct it in place
```

## Copying whole regions

This is item 16 of the spec's [Appendix
B](../goose_spec.md#appendix-b-todo--open-items). Copying one `Node` out of an
array has to stay an error, because its links would be measured from the wrong
place. Copying a whole structure is different. If the target of every link in
a region lies in the region as well, then the region can move or be copied as
bytes and every link still holds.

A program can do this today through an image, at the cost of a second copy and
a verification of something that the program built itself:

```goose
let copied, ok = from_bytes<Node[>..]>(tree.to_bytes());
```

To allow it directly, the checker has to know the region that a link ranges
over. The invariant it has today gives that for the largest region: the target
is in the same root as the field, so an array that is a root of its own holds
all of its links' targets, and a copy of the whole array is sound. For
anything smaller, such as a run of an array or one tree in a pool of trees,
the region would have to be tracked as part of the value's provenance.

What it would open up:

* `copy(tree)`, and assigning or passing such an array by value;
* `realloc_slice` for a run of linked elements, which has to copy when the run
  cannot grow in place ([owning_dynamic_data.md](owning_dynamic_data.md),
  extending slice pools);
* sending a tree through a queue or to a worker, and using a global array of
  linked nodes in one. Appendix B item 9 asks for this as a relaxation of the
  "flat" rule for self-contained values. Today a program sends the image,
  which is flat, and verifies it on the other side.

One complication is known. A link can name a slot past the length of the array
that holds it: popping a limited array leaves its slots readable (spec
[§5.3](../goose_spec.md#53-limited-arrays-k--)), and a live element may hold a
link to a slot that is no longer live. A copy into another representation
keeps the live elements only, so converting between kinds of arrays is refused
for such element types today. A copy that keeps the representation, slots
included, does not have this problem.

## Recognizing a global pool through a parameter

A function that takes a plain reference and stores it as a link into a global
array is refused, even where every caller passes an element of that array:

```goose
struct Node { v: i64, next: Node&<u32>? }
var nodes: Node[>..] = [];
fn set_head(b: Node&) { nodes[0].next .= b; }   // error: this reference is rooted at b
```

`index_of` through a parameter, and a reference read out of a container that
came through one, are refused for the same reason: inside the function the
argument's root is the parameter itself. There are three ways to write this
today:

* declare the link `in nodes`. Where some type names a global pool, the
  specialization key records which arguments point into it, and `set_head`
  and `nodes.index_of(b)` both compile;
* pass the array as well, `fn link(a: Node[>..]&, b: Node&)`, and store
  through `a`, which shows that both have one root;
* give `index_of` a message, `nodes.index_of(b, "not a node")`, which checks
  when it runs.

To lift the restriction, the key would record which global *every* exactly
rooted reference argument points into, not only those that a type names. The
cost is one specialization for each distinct global that is passed, in all
programs, including those that never store a link. That has not been measured.
The benefit is that code using self-relative links can be split into ordinary
functions, which [bench/results.md](../../bench/results.md) lists first among
the things that would extend Goose's advantage in memory use. [Implementation
§10](../implementation.md#10-where-the-compiler-is-more-conservative-than-the-specification)
describes the restriction as it is.

## Images of pool-relative structures

`to_bytes` and `from_bytes` refuse element types that hold pool-relative
links:

```text
to_bytes cannot write Node[>..] out: Node&<u32 in g>? is measured from g, not
from the image
```

An index type is accepted in the same place. The image holds the index, and
`from_bytes` checks it against the length that the named array has when the
image is loaded. A pool-relative link is an index in units of bytes and could
follow the same rule: write the offset, and on loading require that it is
null or the start of an element that the pool has at that time. The order of
loading would then matter as it does for index types, so the pool's own
elements would come first and the tables that point into it after them.

The rule does not cover links between the pool's own elements, since those
elements are not in the pool while their image is verified. Such a structure
needs self-relative links, or indices without an index type, if it is to be
saved. [serialization.md](serialization.md) covers the other limits of images.

## Pools that are not global

The pool of a pool-relative link has to be a global array:

```text
a relative reference's pool must be a global variable; for a local or
parameter pool use the self-relative form
```

A struct is declared outside any function, so its fields have no name for a
local array. What names in types would mean for local arrays and for
parameters is examined in [local_index_types.md](local_index_types.md) (paths
in types), for index types and links together, and is held back there because
of its size. Until then a local structure uses the self-relative form, which
needs no name. A path deeper than one field of a global owner is the topic of
[root_structs.md](root_structs.md) (deeper component paths).

## What was considered and not chosen

The two encodings were compared by building the pool-relative one behind a
flag, for every relative reference in the program, and running the benchmark
suite (large size, September 2026; ratios are self-relative time over
pool-relative time, MSVC v145 / clang):

| Benchmark | Ratio | Reason |
|---|---|---|
| `lru`, relinks six links per hit | 1.04 / 1.41 | A store needs neither the field's address nor a range check, and `&pool[i]` is `i * 16`. |
| `graph`, one-pass linked adjacency | 1.03 / 1.18 | A load adds a base that stays in a register. |
| `bintrees`, builds once and walks | 0.96 / 0.93 | The recursion had to carry the base as a hidden argument. |
| `calc` | does not compile | A reference read out of a container had no known base. |

* **Self-relative only** was the simplest choice. It left relinking slower,
  and could not express a narrow link from one array into another.
* **Pool-relative only** was the fastest for relinking. It made recursion pay
  for a hidden argument, changed what every width bounds, and needed a
  fixpoint over the program to find each pool. It also ruled out a reference
  read out of a container wherever two pools of its type are in scope.
* **The compiler's choice per array** was not viable, because the encoding
  decides what the declared width means.
* **Both, chosen per field**, is what Goose has. Because the declaration names
  the pool, no fixpoint and no hidden argument is needed, and existing
  self-relative programs kept their meaning.

With it, `lru` holds 8-byte slots of `Node&<u32 in pool>?` in its map. It is
level with its own index version under MSVC and 1.31 times faster under clang.
MSVC schedules the load of base plus offset worse than clang does, which is
most of what is left between the two compilers on that benchmark.
