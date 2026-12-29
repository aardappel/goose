# Extending index types and `checkfree`

<details>
<summary>Table of contents</summary>

- [1. What Goose has](#1-what-goose-has)
- [2. What an extension has to keep](#2-what-an-extension-has-to-keep)
- [3. Facts and messages](#3-facts-and-messages)
  - [3.1 The result of `index_of`](#31-the-result-of-index_of)
  - [3.2 What the errors cannot say yet](#32-what-the-errors-cannot-say-yet)
  - [3.3 An id in a field](#33-an-id-in-a-field)
- [4. The types](#4-the-types)
  - [4.1 A narrow optional id into an array that grows](#41-a-narrow-optional-id-into-an-array-that-grows)
  - [4.2 `match` on an optional id](#42-match-on-an-optional-id)
  - [4.3 Reading ids as plain integers](#43-reading-ids-as-plain-integers)
  - [4.4 Loops that give ids](#44-loops-that-give-ids)
  - [4.5 Threads and C](#45-threads-and-c)
- [5. Code generation](#5-code-generation)
  - [5.1 Testing for null by the sign](#51-testing-for-null-by-the-sign)
  - [5.2 Converting in lanes](#52-converting-in-lanes)
  - [5.3 What is not measured](#53-what-is-not-measured)
- [6. Programs and tests](#6-programs-and-tests)
  - [6.1 Programs to convert](#61-programs-to-convert)
  - [6.2 The fuzzer](#62-the-fuzzer)
- [7. Which arrays a type may name](#7-which-arrays-a-type-may-name)
- [8. What was considered and not chosen](#8-what-was-considered-and-not-chosen)

</details>

An index read out of another array, `dist[adj[k]]`, is the bounds check that
no analysis removes, because whether it is in range depends on the contents
of one array and the length of another. Goose has a type for such an index,
which moves the check to where the index enters the program, and a function
qualifier that has the compiler confirm that no check is left in a loop.
[Section 1](#1-what-goose-has) says where both are specified. The rest of
this document is about what they do not do yet.

## 1. What Goose has

* **Index and bound types.** `u32 in nodes` is an integer below `nodes.len`
  wherever it can be observed, and `u32 upto nodes` one that is at most the
  length. `nodes` is a global array: a grow-only one, a fixed-size one, or
  such a field of a global root struct. An array that a type names never
  shrinks ([spec §3.11](../goose_spec.md#311-index-and-bound-types),
  [reference §15](../reference.md#15-index-types-and-checkfree-functions)).
* **Optional index types.** `u32 in? nodes` is an index or `null`, stored as
  the width's highest value. A test of a local narrows it to the index, as a
  test of a `T?` narrows that to a `T&`.
* **`checkfree fn`.** The compiler rejects the function if a bounds check is
  left in it or in what it calls. The spec lists the checks that every
  implementation must prove there
  ([§7.14](../goose_spec.md#714-checkfree-fn-no-bounds-check-left)).
  [`abortfree fn`](../goose_spec.md#719-abortfree-fn-nothing-left-that-can-abort)
  asks for no check of any kind.
* **The proof.** The bounds-check pass takes the bound from the type, against
  the array's current length. It relates two lengths where the index is of
  one array and used on another, and it finds a reference parameter that is
  the named global at every call
  ([implementation §5.11](../implementation.md#511-verification)).
* **Two idioms.** A program keeps its arrays in one global root struct
  ([a context whose ids need no
  checks](../reference.md#a-context-whose-ids-need-no-checks)). A library is
  generic over the type of its ids, and the program that uses it fills in an
  index type of its own global ([a library whose ids need no
  checks](../reference.md#a-library-whose-ids-need-no-checks)).

**What it is worth.** Mostly the guarantee, and less the time. A
breadth-first search over a million nodes and eight million edges took
0.606 s with index types and 0.628 s with plain `u32` in the same layout,
which is within noise: the checks it drops are well-predicted branches in a
walk bound by memory. A gather loop, `out[i] = verts[idx[i]] * 2.0 + 1.0`
over four million indices, gained 5 to 9%. Both were built with clang-cl 22
at its default x64 target. An A\* search gained more
([local_index_types.md](local_index_types.md) (index types for arrays that
are not global) has it, with other programs). So a proposal below that is
argued by speed needs a measurement of its own.

## 2. What an extension has to keep

An index type removes a check on the strength of a value stored long before.
What makes that sound is short, and every extension has to leave it true:

* *A value is in range when it is made.* Three things make one: the checked
  conversion `x as (u32 in a)`, a loop between bounds of one array, and a
  read of storage that has the type.
* *It stays in range.* The array never shrinks. Only a value of the type can
  be stored into storage of the type, arithmetic gives plain integers, the
  type has no default, and no operation writes its storage as bytes.
* *It stays in the program instance whose array it was checked against.* An
  image is verified when it is read, and an index of a grow-only array does
  not pass between threads or to C.

An implementation adds three constraints.

* *The type checker fails closed.* The type is stripped from every operand
  and is accepted only at a destination that names the same array
  ([implementation §3.13](../implementation.md#313-relative-references-and-pools)).
  A new rule that picks an integer result by its width, or copies an
  operand's type along, is where a leak would start.
* *A wrong narrowing is an unchecked access.* For a `T?` it would be a crash
  on a null pointer. The one hole found while `in?` was written was of this
  kind: `&m` taken inside a region that had already narrowed `m` left it
  narrowed.
* *Null is the highest value of the width.* An index has the same bits in
  `u32 in a` and `u32 in? a`, so converting one to the other is no
  instruction, and `m as (u32 in a)` needs only the bounds check. In return
  no index may equal the null, two widths have different nulls, and zeroed
  memory is not null.

## 3. Facts and messages

### 3.1 The result of `index_of`

`a.index_of(r)` gives an `i64`, and the bounds pass knows nothing of it. The
way back from a reference to an id therefore keeps a check:

<!-- fragment -->
```goose
let i = nodes.index_of(r) as (u32 in nodes);     // checked
```

The library's `slot_pool` already says so much of its own results:
`alloc_index` has the clause `ensures 0 <= i && i < pool.items.len`, and
`pool.alloc_index(v) as (u32 in pool.items)` keeps no check.

The fact `0 <= t < a.len` cannot simply be stated of every `index_of`. A link
into a grow-only array may point at a slot that a `clear` removed (spec
[§5.1](../goose_spec.md#51-grow-only-)), and its index is then past the end:

```goose
struct N { v: i64 }
var a: N[>..] = [];
var keep: (N&<u32 in a>)[>..] = [];

fn main() {
    a.push(N { v: 1 });
    a.push(N { v: 2 });
    keep.push(a[1]);
    a.clear();
    a.push(N { v: 9 });
    print(a.index_of(keep[0]), " ", a.len);      // 1 1
}
```

It holds in two cases, and they are the ones that matter:

* `a` is an array that an index type names, which never shrinks. This is
  every conversion of the result into an index type of `a`.
* The call has a message, `a.index_of(r, "...")`, which checks the index
  against the current length as it runs.

Returning an index type instead of an `i64` was the other way. It would break
code that computes with the result in place.

### 3.2 What the errors cannot say yet

The error for a check left in a `checkfree` function names the check, the
calls that lead to it, and what the analysis lacked. `goose check --claims`
gives the same reasons for every function. Two reasons are not among them,
because the pass does not keep where its facts came from.

* **A length that was changed.** Here the `assert` that the error asks for is
  already in the function, and what undid it is the call in between:

  <!-- fragment -->
  ```goose
  checkfree fn f(d: i64[>..]&, i: u32 in nodes) -> i64 {
      assert(d.len >= nodes.len);
      drop_last(d);                 // pops an element
      return d[i];
  }
  ```

  ```
  checkfree fn f keeps a bounds check: nothing shows i < d.len; i is a u32 in
  nodes, and `d` may be another than `nodes`, so `assert(d.len >= nodes.len)`
  where neither changes after it would settle it
  ```

  It should name the call, or the `pop`, that changed `d`. That needs the
  statement behind each generation of a length
  ([implementation §5.2](../implementation.md#52-bases-and-generations)).
* **A caller that established less.** A function's entry facts are what all
  its calls agree on, so one call can take a fact away from it. The error
  should name that call, which needs the pass to know which one dropped the
  fact. A [`requires`
  clause](../goose_spec.md#717-requires-what-every-call-must-establish) has
  made this less pressing: with the precondition in the signature, the error
  is at the call that does not meet it.

### 3.3 An id in a field

A test says something lasting of a local or a parameter only. A link in an
element has to be read into a local before the test is of use:

<!-- fragment -->
```goose
if nodes[i].next { total += nodes[nodes[i].next].value; }        // an error
let n = nodes[i].next;
if n { total += nodes[n].value; }                                // no check
```

The same holds of a `T?` in a field, and of a plain integer in one:
`if t.pos < t.tape.len { t.tape[t.pos] }` keeps its check.

One question is behind all three: when does what a test showed of `x.next`
stop being true? At a write to any field that may be the same one, at any
call that may make such a write, and at any growth of the array that the
struct lies in. For an `in?` or a `T?` the rule would be the type checker's,
and the bounds pass gets the result from the type. For a plain integer it
would be a new kind of fact in the pass.

How much there is to gain, counted over the index checks that programs keep
today, with those whose index reads a field. The second number is the most
that facts about fields could remove:

| Programs | Kept index checks | Index reads a field |
|---|---:|---:|
| `bench` | 411 | 50 |
| `samples` | 216 | 21 |
| `goose_in_goose` | 16, and 19 conversions | 10, all conversions |

Not all of those would go. Eight of the 21 in `samples` are ids in Mini Doom's
map data, such as `sides[line.front]`. Few of them follow a test, and an index
type settles them where a fact about the field does not. Eight of the ten in
`goose_in_goose` hold because of what kind of node the link is on, which no
analysis of fields finds.

So this can wait until a program is found whose kept checks need it. For
optional ids the gain is one line of source per use, at a place where the
error already says what to write.

## 4. The types

### 4.1 A narrow optional id into an array that grows

`u16 in? nodes` is an error for a grow-only `nodes`. The highest value is the
null, and an array that grows past 65,535 elements would have an element with
that index. A link of two bytes is what a compact node wants, so this is the
extension of the types with the clearest use.

It takes a check that the array has not grown past its last free value, and
there are two places for it:

* **At every growth** of an array that such a type names. Every conversion
  stays as it is, and the failure is at the `push` that is one too many. All
  code that grows the array pays, with one well-predicted compare.
* **At every conversion** into the type. A growth stays as it is. The
  implicit conversion from `u16 in nodes`, which costs nothing now, becomes a
  check that can abort without anything in the source to show it.

The first keeps "no code" for the implicit conversion, which is the property
the choice of null was made for. For `abortfree` code it makes a `push` to
such an array something that may fail, as one to a limited array is.

### 4.2 `match` on an optional id

`match m { null => ..., n => ... }` would bind the index where there is one.
Today `null` is no pattern, for an `in?` or for a `T?`, and the program is
written with `if m { ... } else { ... }`, which narrows `m` itself. The two
types should get it together, since they share the rest of the way they are
tested. It adds nothing that cannot be said now.

### 4.3 Reading ids as plain integers

A `NodeId[:]` is not a `const u32[:]`, so a function that sums, prints or
writes out plain integers does not take an array of ids. Nothing is written
through a read-only view, so the conversion would be sound. It needs a
subtyping rule that types do not have today: two types are equal or they are
not, and slices of them follow. What the rule must not do is let the view be
copied back into a writable one, which is the direction that writability
already guards (spec [§9.5](../goose_spec.md#95-writability)).

### 4.4 Loops that give ids

`for i in lo..hi` between bounds of one array gives `i` that array's index
type. `for i in nodes.len` and `for x, i in nodes` give an `i64`, though each
`i` is as surely an index of `nodes`. Storing one is a conversion, which the
analysis proves and the source still has to spell:

<!-- fragment -->
```goose
for v in nodes.len { order.push(v as NodeId); }      // no check, but the cast
```

An `i64 in a` would let such a loop give an index that is still the `i64`
every other `.len` loop has. Index types are unsigned only, so it is a new
form of the type, and giving existing loops a new type changes which
instantiations of generic functions existing programs make. Both make this a
change to weigh against one cast per loop.

### 4.5 Threads and C

Both are refusals that are wider than they need to be.

* **An index as a spawn argument.** The arguments of `thread_spawn` may hold
  no index type of a grow-only array, because each thread program's copy of
  the array grows on its own. An argument is probably safe all the same: the
  worker's copy of `a` is taken at the spawn, so it is as long as the array
  the index was checked against. The condition is that the worker uses `a`,
  or there is no copy. A queue stays closed, since a message can arrive after
  either copy has grown.
* **An index passed to C by value.** An `extern fn` may take no index type at
  any depth, since C code is not checked against the array. A parameter that
  C only reads by value could be allowed. A result, a pointer to storage of
  the type, and any parameter of an `export fn` could not.

## 5. Code generation

### 5.1 Testing for null by the sign

An array of at most 2^31 elements has no index with the top bit set, so the
null is then the only negative value of a `u32 in? a`. The default stack
reservation of 2 GB makes that true of every grow-only array. The generated C
could test the sign for those arrays and compare with `0xFFFFFFFF` for larger
ones, under the same `#if` that limits the array's length now. No stored value
changes and no index is lost.

On x64 it is not worth it where the index is then used: `test eax, eax; js`
replaces `cmp eax, -1; je`. List walks and a recursive tree sum, timed with
clang 20, gcc 13 and MSVC 14.44 on a Ryzen 9950X3D, differed by at most 4%
either way, and a search in a binary tree showed no consistent difference.
Counting the non-nulls, which never uses an index, ran 1.2x as fast under
clang, 0.87x as fast under gcc, and 3.5x as fast under MSVC, which vectorizes
that form only.

On ARM64 the sign test is one instruction, `tbnz`, where the comparison is
`cmn` and `b.eq`. That is the case worth timing, and nobody has.

### 5.2 Converting in lanes

A `simd for` runs lookups by ids and null tests in lanes. A conversion
`x as NodeId` that keeps its check, of a value that differs between
iterations, is done one lane at a time, and `goose check --simd-report` says
so of the line. That is the loop that validates an index buffer, which is
where index types put the checks.

### 5.3 What is not measured

* **MSVC.** A check that stays prevents vectorization there outright. A blur
  with nine of them ran 1.75x slower. No program with index types has been
  timed under it.
* **Gather instructions.** The gather loop of section 1 ran without them. With
  AVX2 or AVX-512 the check may weigh more, or a `simd for` may be the better
  way to write the loop.
* **A null test in lanes**, which is an ordinary comparison.

## 6. Programs and tests

### 6.1 Programs to convert

These need no new feature and would show what is missing.

* **Mini Doom** (`samples/31_mini_doom.goose`) keeps 42 checks of an id that
  was read, passed or returned as a plain integer and used on a global table:
  sectors, sides, pictures. All but a few of those tables never shrink. They
  look like the cheapest checks to remove in the repository. Doing it would
  also show what the hints of the `--claims` report are missing.
* **`goose_in_goose`** writes its optional ids by hand
  (`test/goose_in_goose/context.goose`). Ten structs
  hold a bound type, one past the element, with 0 for none, and fourteen
  functions convert to and from them, eight of those with a check. With
  `in?` the structs become ten aliases. The functions go, and the checks
  stay where the node's kind is what says that the link is there. The
  fixture compiles its own sources, so its compiler has to learn `in?` and
  narrowing first.

### 6.2 The fuzzer

A quarter of the programs of `bench/bce_fuzz.py` index with ids through
parameters that may be another array, with growth in between. Not generated
yet:

* ids loaded out of arrays and fields, and stored back;
* branch joins of ids of one array and of two;
* ids passed through generic code;
* bound types and the loops they give;
* optional ids. When narrowing was written, a separate generator ran 6,929
  random programs over two such variables, their closures, references, loops
  and branches, with every check kept, and none used a null. It is not part
  of the repository.

## 7. Which arrays a type may name

A type names a global array that never shrinks. The three questions that
raises are worked out in [local_index_types.md](local_index_types.md): how to
empty an array that a type names, how a worker gets a copy of a root struct
whose arrays are named, and what a type that names an array of a local or a
parameter would be.

## 8. What was considered and not chosen

* **A smarter analysis instead of a type.** An analysis of array contents was
  implemented and dropped. It proved 6 of the 10 checks left in one graph
  benchmark and changed no timing
  ([bench/adoption.md](../../bench/adoption.md)). It cannot help where the
  data comes from outside the program, since the fact is then false until
  something checks it.
* **Relative references only.** A link `Node&<u32 in nodes>` is also checked
  once, when it is stored. It reaches one element, and an id also reaches
  every parallel array, can be compared, sorted and computed with, and leaves
  the process as it is.
* **A bound type for an absent id**, one past the element with 0 for none, or
  a sentinel in a plain integer. The first needs a struct to stop an id from
  converting into it, and the second keeps its checks. `in?` replaced both.
* **`NodeId?` as the spelling.** `T?` is an optional *reference* for every
  `T`, and generic code relies on it: `find` returns a `T?` to the element.
* **Null as 0, with the index biased by one**, as relative references have it.
  The index would then differ from what an image, a debugger, a GPU buffer or
  a `bytes_of` view shows. The highest value is also what such data already
  uses: `0xFFFFFFFF` restarts a primitive in an index buffer.
* **The whole top bit as null.** It gives up half of the indices for a test
  that is no faster on x64 where the index is used.
* **Facts about fields instead of `in?`.** They would have left the hand-written
  form in place, for the few checks counted in
  [section 3.3](#33-an-id-in-a-field).
* **A plain type for `var u = q[i]`**, so that a later `u = 0` is accepted. The
  variable takes the index type instead, because a loop that walks with a
  `var` would otherwise need the type written out. The error for the
  assignment says what the type is.
* **Every callee of a `checkfree fn` declared `checkfree`.** It would put the
  word on every small helper, whether it indexes anything or not. What a
  `checkfree` function calls is judged where it runs instead.
* **An unchecked conversion.** `x as! (u32 in a)` is an error, so that a value
  of the type is always one that was checked.
* **Other names.** `proven` and `boundsfree` were weighed against `checkfree`.
  Names that read as permission to skip checks were ruled out, since the
  qualifier removes none.
