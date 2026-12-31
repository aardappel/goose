# Nested growth: trees built in place in one array

A type may hold a `T[]` of itself ([spec §3.4](../goose_spec.md#34-placement-rules-what-may-contain-what)),
and a recursive function builds such a tree in place, by returning a `T[>..]`
that it pushes the results of its own calls into
([§7.8](../goose_spec.md#78-recursion)). A whole tree is then one flat value in
one run of bytes, with no links and no pool:

```goose
struct Member { key: u8[varint], val: Json.. }
enum Json {
    Null,
    Num { v: f64 },
    Str { s: u8[varint] },
    Arr { kids: Json..[] },
    Obj { members: Member[] },
}
```

Which container may grow at any time follows from the nesting of the calls, so
everything is decided when compiling, and nothing is checked at run time. How it
is compiled is in [implementation.md](../implementation.md) (§3.2, §3.11, §6.5).
[Goose issue 100](https://github.com/aardappel/goose/issues/100) has the
discussion that led to it.

This note records what the feature turned out to be good and bad at, from
writing the same six programs with and without it, and what could still be
added. The measurements are in
[bench/nested_growth.md](../../bench/nested_growth.md).

<details>
<summary>Table of contents</summary>

- [1. What it is good at](#1-what-it-is-good-at)
- [2. What it cannot do](#2-what-it-cannot-do)
- [3. Is it too restrictive](#3-is-it-too-restrictive)
- [4. What could be added](#4-what-could-be-added)
  - [4.1 A child held directly](#41-a-child-held-directly)
  - [4.2 Walking without recursion](#42-walking-without-recursion)
  - [4.3 Append handles](#43-append-handles)
- [5. Options not worth adding](#5-options-not-worth-adding)
- [6. Prior art](#6-prior-art)

</details>

## 1. What it is good at

The programs are a JSON parser, an S-expression reader, an infix expression
parser, a quadtree over points, a trie of words, and complete trees of several
arities. Each is compared with a pool of nodes linked by 4-byte relative
references, which is how Goose programs held trees before.

* **The code is the plain recursive one.** A recursive-descent parser returns
  the node it parsed. The linked form cannot be written that way as directly: a
  function in a recursive cycle has nowhere of its own to put a node, so it
  pushes into a pool from outside the cycle, links siblings by patching the
  previous one, and hands back a reference. The programs are about as long
  either way, but there is nothing in the nested ones to link wrongly.
* **Memory.** No links, no padding of small variants to the size of large ones,
  and strings inside their node. That took a quarter to two thirds off all of
  the trees but one (section 2).
* **A tree is a value.** It is copied by one `memcpy`, compared, printed, saved
  with `to_bytes`, verified by `from_bytes`, and sent to a worker, with no code
  of its own and no relocation. A pool of links needs a base to be relative to.
* **Skipping is free.** Each nested array has its size in bytes in front, so
  going past a child does not read it. Looking up a member of a large document
  touches only the keys on the path, where a linked list of children lies
  scattered over the pool. In the JSON program that made lookups twice as fast.
* **Failure is clean.** An error found deep in the input leaves by one
  `return ... from`, and the half-built tree is gone. With a pool the nodes made
  so far stay in it.
* **Safety costs nothing.** Growing an ancestor while a part of it is being
  built, keeping a view of a tree past its function, and pushing into a
  finished node are all compile errors, by rules the language already had
  (§1.3(4), §9.2, §4.4).

Building costs the same as pushing linked nodes, or less. Full walks go both
ways, depending on the shape (section 2).

## 2. What it cannot do

* **Only depth first, parent first.** A node's own bytes come before its
  children's, so a function must know which node it builds before the first
  child is there. A left-associative binary tree fails that test: on reading
  `a + b`, the parser finds out that `a` is a left operand only after it has
  built it. The expression parser had to give each precedence level a list of
  terms instead. That shape follows the grammar and evaluates as fast, but every
  lone operand is wrapped in a node per level, which made this the one tree that
  takes more memory than its linked form. The same goes for anything
  built bottom up, such as merging the two lightest trees in Huffman coding.
* **A finished node is finished.** Children are never added, removed or
  replaced. An edit is a rebuild that copies the untouched subtrees, which is
  fast (a `memcpy` each) but still in the size of the tree. Fixed-size fields
  can be assigned, so counts, totals and flags are fine.
* **No random access.** Children vary in size, so `kids[i]` does not exist, and
  neither do binary search over children or an array of references kept beside
  them for free. A trie node with 26 possible children is scanned.
* **No links while building.** A recursive builder cannot store a reference to a
  node it is building (the cycle store rule, §7.8). Self-relative parent links
  can be filled in by a second pass, and then the tree can no longer be
  copied. Nothing is shared either: a DAG becomes a tree.
* **Reading needs recursion.** There is no way to step through a tree in one
  loop, so a query that prunes subtrees pays for a call per node. The quadtree
  written by hand as a flat array of nodes in the same order, each with the
  place where its subtree ends, answers its queries in two thirds of the time.
* **A full walk of small nodes is slower than following links.** Links laid out
  in the order of the walk are read as sequentially as the bytes are, and going
  past an inline element takes its size, which depends on its tag. The walks
  took from a fifth less time than the linked ones (nodes with text inline) to
  60% more (nodes with nothing in them).
* **Depth is native stack**, when building and in every walk the compiler
  generates (`==`, printing, verifying). A parser of untrusted input has to
  count its depth. `from_bytes` refuses images nested deeper than 1000.
* **One result at a time.** Only the array or the literal being returned may be
  open across the recursive call. A function that builds a tree and also
  collects, say, all its names into a second array takes that one from outside
  the cycle.
* **A growable field is spelled `T[]`.** It says what the field is once built,
  not that it was grown. `T[>..]` in that place is an error that names the
  other spelling.

## 3. Is it too restrictive

Not for what it is for. Parsers, deserializers, spatial indexes over a known
set, and conversions from one tree to another all produce a tree in the order
of its bytes, and all of them could be written without fighting the checker.
What does not fit is a tree edited in place, which needs links whatever the
language offers, and bottom-up construction. A program can tell which it has
before it writes any code: it is one question, whether a node is known before
its children are.

So there is no case yet for the options that decide at run time (section 4.3).
They would add an iterative parser of any depth, and growth points chosen by
data, but neither edits nor bottom-up trees.

## 4. What could be added

### 4.1 A child held directly

An array is the only way for a type to hold itself, so a node with exactly two
children says `kids: Expr[]`, with the count checked by the program, or none at
all. A payload that holds its own type directly, as in
`enum Expr { Num { v: f64 }, Neg { e: Expr.. }, Add { l: Expr.., r: Expr.. } }`,
would be just as finite, since some variant does not hold it. It needs:

* the rule that a value must be able to end: some variant whose payload does
  not contain the type, for each type on the cycle;
* sizes: a field behind a direct child is found by walking the child, unless
  the bytes it takes are stored in front of it as they are for an array;
* the checker and the generated walkers as they are, since both follow
  recursive types already.

It would take the 8-byte prefix off each such child, and the wrapper array out
of the source. It does not help with building bottom up.

### 4.2 Walking without recursion

The bytes are a tape in depth-first order, and a loop over them that visits
every node, with a way to go past the current one's children, would close the
gap to the hand-written flat quadtree. The reason it does not exist is typing:
a tree like `Json` has nodes of two types (`Json..` and `Member`) and a loop has
one element type. For a type that holds only itself, `for n, depth in
descend(tree)` could yield references, and a `skip` statement could go past a
subtree. Worth doing if such queries show up in real programs.

### 4.3 Append handles

A handle on a nested array, which may push whenever that array still ends at the
top of its stack, checked by comparing the two at each push. It would allow an
iterative parser that keeps its open containers in an array of handles, for
input of any depth. What it takes:

* **The end has to be derived again.** Pushing into a child moves the end of
  every ancestor. A handle that caches its array's end is right for the
  innermost one only, and going back to a parent has to walk its last element
  (or take the child's handle, `parent.resume(child)`) to see that everything
  behind the cached end is inside that element.
* **Stored sizes are wrong while a node is open**, and are put right as handles
  go back to their parents, so whole-tree operations have to wait until then.
* **A growable root.** `var doc: Json.. = ...` would have to own its stack's
  top.
* **The failure is a run-time abort**, in the order in which a program pushes
  into the handles it holds. That is the one place where this would leave the
  language's way of deciding such things when compiling, and it is why it waits
  for a program that needs it.

The pushes that the present feature accepts are those for which that comparison
is known to hold, so it would become the check elimination of this one, as
bounds-check elimination is for indexing.

## 5. Options not worth adding

* **Handles tracked by flow**, opened and closed by statements, with the checker
  proving which one is open. The most work in the checker, for programs that a
  small restructuring turns into nested calls or `build` blocks.
* **A data stack per container.** A document has thousands of containers. Stacks
  are for a handful of large independent buffers
  ([owning_dynamic_data.md](owning_dynamic_data.md)).
* **Moving what follows, to insert in the middle.** In the size of the document
  for each insertion, and every reference past that point would dangle.

## 6. Prior art

* **GNU obstacks**: one object at a time may grow, and a finished one is fixed.
  This is the same with the growing object allowed to lie inside the one being
  grown, and with the discipline checked.
* **FlatBuffers' builder** forbids starting a table while another is unfinished,
  for the same reason, and has children built before their parents, so that
  offsets point backwards. Goose builds parents first and fills in the counts and
  sizes afterwards.
* **Protocol Buffers** nest messages with a varint length in front, which must be
  known before the message is written: hence a pass that computes sizes, or a
  buffer per level. Fixed-width prefixes are what make one pass enough here.
* **simdjson's tape** is an array in depth-first order in which a container says
  where it ends, built in one pass by a parser with an explicit stack of open
  containers. The finished tree here has the same shape.
