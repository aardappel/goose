# Nested growth: trees built in place in one array

A type may hold values of itself ([spec §3.4](../goose_spec.md#34-placement-rules-what-may-contain-what)),
as a `T[]` or as a field, and a recursive function builds such a tree in place,
by returning a literal with the results of its own calls in it, or a `T[>..]`
that it pushes them into ([§7.8](../goose_spec.md#78-recursion)). A whole tree is
then one flat value in one run of bytes, with no links and no pool:

```goose
struct Member { key: u8[varint], val: Json.. }
enum Json {
    Null,
    Num { v: f64 },
    Str { s: u8[varint] },
    Arr { kids: Json..[] },
    Obj { members: Member[] },
}
enum Expr {
    Num { v: f64 },
    Add { l: Expr.., r: Expr.. },
}
```

Which container may grow at any time follows from the nesting of the calls, so
everything is decided when compiling, and nothing is checked at run time. How it
is compiled is in [implementation.md](../implementation.md) (§3.2, §3.11, §6.5).
[Goose issue 100](https://github.com/aardappel/goose/issues/100) has the
discussion that led to it.

This note records what the feature turned out to be good and bad at, from
writing the same seven programs with and without it, and what could still be
added. The measurements are in
[bench/nested_growth.md](../../bench/nested_growth.md).

<details>
<summary>Table of contents</summary>

- [1. What it is good at](#1-what-it-is-good-at)
- [2. What it cannot do](#2-what-it-cannot-do)
- [3. Is it too restrictive](#3-is-it-too-restrictive)
- [4. What could be added](#4-what-could-be-added)
  - [4.1 A parent put in front of a finished child](#41-a-parent-put-in-front-of-a-finished-child)
  - [4.2 Walking without recursion](#42-walking-without-recursion)
  - [4.3 Append handles](#43-append-handles)
  - [4.4 Saving and loading parent links](#44-saving-and-loading-parent-links)
- [5. Options not worth adding](#5-options-not-worth-adding)
- [6. Prior art](#6-prior-art)

</details>

## 1. What it is good at

The programs are a JSON parser, an S-expression reader, an infix expression
parser, a calculator that takes derivatives of prefix expressions, a quadtree
over points, a trie of words, and complete binary trees. Each is compared with a pool of nodes linked by 4-byte relative
references, which is how Goose programs held trees before.

* **The code is the plain recursive one.** A recursive-descent parser returns
  the node it parsed. The linked form cannot be written that way as directly: a
  function in a recursive cycle has nowhere of its own to put a node, so it
  pushes into a pool from outside the cycle, links siblings by patching the
  previous one, and hands back a reference. The programs are about as long
  either way, but there is nothing in the nested ones to link wrongly.
* **Memory.** No links, no padding of small variants to the size of large ones,
  and strings inside their node. The nested trees used 17% to 66% less space
  than their linked forms across the seven programs.
* **A tree is a value.** It is copied by one `memcpy`, compared, printed, saved
  with `to_bytes`, verified by `from_bytes`, and sent to a worker, with no code
  of its own and no relocation. A pool of links needs a base to be relative to.
* **Rewriting from the top down** takes nothing but the recursion: a derivative
  is one literal per rule, with `copy` for each subtree that stays, which is one
  `memcpy`. Written that way it ran almost twice as fast as copying linked nodes.
* **Skipping is free.** Each nested array has its size in bytes in front, and so
  has each node with children as fields, so going past a child does not read it.
  Looking up a member of a large document touches only the keys on the path,
  where a linked list of children lies scattered over the pool. In the JSON
  program that made lookups twice as fast.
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
  lone operand is wrapped in a node per level. This tree saves the least
  space (17%). The order of construction also matters for anything built
  bottom up, such as merging the two lightest trees in Huffman coding, and
  for a rewrite that has to see its rewritten children first, such as folding
  constants.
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
  copied. Links to nested parents also limit what can be read back from an
  image ([section 4.4](#44-saving-and-loading-parent-links)). Nothing is
  shared either: a DAG becomes a tree.
* **Reading needs recursion.** There is no way to step through a tree in one
  loop, so a query that prunes subtrees pays for a call per node. The quadtree
  written by hand as a flat array of nodes in the same order, each with the
  place where its subtree ends, answers its queries in two thirds of the time.
* **A full walk of small nodes in arrays is slower than following links.** Links
  laid out in the order of the walk are read as sequentially as the bytes are,
  and going past an inline element takes its size, which depends on its tag. The
  walks took from a fifth less time than the linked ones (nodes with text inline)
  to 60% more (nodes with nothing in them). Children held as fields need no loop
  and no count, and walk about as fast as links do.
* **Depth is native stack**, when building and in every walk the compiler
  generates (`==`, printing, verifying). A parser of untrusted input has to
  count its depth. `from_bytes` refuses images nested deeper than 1000.
  [Section 4.2](#42-walking-without-recursion) describes an option for the
  generated walks.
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

### 4.1 A parent put in front of a finished child

A finished child that is still the last thing on its stack can become the first
child of a new node by moving its bytes up by the size of the node's head (tag,
size, the fields before it), since nothing inside it depends on where it lies
unless it has self-relative references. That is what infix parsing needs:

```goose
var l: Expr.. = product();
while at('+') { l = Expr.Add { l: move(l), r: product() }; }   // Not possible now.
```

What it takes:

* **A local that a recursive function may have.** Such a function may hold only
  the variable-size local that every return hands back (§7.8). `l` is that one,
  and `r` is built behind it as a push would be.
* **A replacement in place.** `l` changes its variant, which is sound where
  nothing refers into it: the condition a shrink of an array already has (§9.2).
  This alone is enough to fold constants: build the node with its folded
  children, and make it a number if both of them are.
* **The cost.** Each step moves all that came before, so a chain of `n` operands
  moves in the order of `n²` bytes. That is nothing for source text and wrong for
  a list with a million elements, and the spelling should show it.

This would lift the limit that matters most in section 2, at compile time only.
It is the first of these to add if a program needs it.

### 4.2 Walking without recursion

The bytes are a tape in depth-first order, and a loop over them that visits
every node, with a way to go past the current one's children, would close the
gap to the hand-written flat quadtree. The reason it does not exist is typing:
a tree like `Json` has nodes of two types (`Json..` and `Member`) and a loop has
one element type. For a type that holds only itself, `for n, depth in
descend(tree)` could yield references, and a `skip` statement could go past a
subtree. Worth doing if such queries show up in real programs.

The compiler could also generate iterative walks for `from_bytes`, structural
equality and printing, independently of any new loop syntax. An explicit
stack would keep the position at which to resume each parent after visiting a
child. This would move the cost of depth off the native stack. Verification
could keep its depth limit to bound the space it uses on untrusted input.
Recursive builders would still use the native stack.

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

### 4.4 Saving and loading parent links

Consider a tree stored as one root in a `T[>..]`, as in
[`recursive_links.goose`](../../test/codegen/recursive_links.goose).

```goose
struct T { v: i64, up: T&<u32>?, sub: T[] }
```

Once the tree is built, each child can point back to its parent through
`up`. The offset is relative to the field itself, so `to_bytes` preserves
it when it copies the whole array. The difficulty is verifying where that
offset lands when reading the image back.

For variable-size elements, `from_bytes` first records the start of each
outer element. It then checks each link against those starts, also allowing
the payload of an outer element with the matching variant tag
([spec §12](../goose_spec.md#12-builtins-the-standard-library-and-what-v1-leaves-out)).
The root is an outer element, so a child's link to the root passes. A
grandchild's link to its parent lands inside the root's `sub` array. That
parent has no recorded start, so `from_bytes` rejects the whole image and
returns an empty array and `false`.

There are two ways to handle this.

1. **Rebuild the links after loading.** Save the image while the nullable
   `up` fields are still null, or clear them before saving. After a successful
   read, walk the tree once and set each child's `up` to the parent that
   contains it. This works today because containment determines the parent.
   It cannot recover arbitrary links between nodes.
2. **Teach the verifier about nested targets.** During the first pass, record
   the starts of nested `T` elements too. The link pass could then accept
   those targets, retaining the type and variant tag checks. An offset
   inside the image alone proves too little, since it could land in a
   scalar field or an element of another type. This would preserve stored
   links at the cost of tracking more targets. A valid link to a `T` would
   still give no guarantee that it points to the actual parent.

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
