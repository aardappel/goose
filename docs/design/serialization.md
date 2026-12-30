# Serialization: what is still open

<details>
<summary>Table of contents</summary>

- [What Goose has today](#what-goose-has-today)
- [A verified view](#a-verified-view)
- [Loading a file in place](#loading-a-file-in-place)
- [Links into fields of elements](#links-into-fields-of-elements)
- [Fixed and limited destinations](#fixed-and-limited-destinations)
- [Structures through queues](#structures-through-queues)
- [Several arrays that belong together](#several-arrays-that-belong-together)
- [Limits of size and host](#limits-of-size-and-host)
- [What was considered and not chosen](#what-was-considered-and-not-chosen)

</details>

A structure whose links are self-relative references is already its own file
format: its bytes mean the same wherever they are, so saving is a write and
loading is a read, with no pointers to fix. Goose has builtins for both, and
the loading one verifies the bytes. This note is about what they do not do.
The builtins are specified in [spec
§12](../goose_spec.md#12-builtins-the-standard-library-and-what-v1-leaves-out),
explained in the [reference](../reference.md#23-serialization), and their
exact contract is in [implementation
§6.9](../implementation.md#69-generated-walkers).

## What Goose has today

| Builtin | Result |
|---|---|
| `to_bytes(a)`, `to_bytes(a, out)` | an image: the byte count as a varint, then the elements' bytes |
| `bytes_of(a)` | the elements' bytes alone, as a read-only view |
| `from_bytes<T[>..]>(bytes)` | a new array and `true`, or an empty one and `false` |

`from_bytes` is the only operation in the language that makes references from
data the program did not compute. An unchecked offset could name any address,
which is the kind of error that Goose excludes everywhere else ([spec
§9](../goose_spec.md#9-references-lifetimes-and-safety)). It therefore walks
the image before it accepts it: every element is complete, every tag, boolean,
length and varint is valid, every index type is within its array, and every
link lands on the start of an element of the same image. Afterwards the array
cannot be told from one that the program built. The verifier is generated for
each element type.

What this fixes for the future:

* **Verified means safe, not intact.** An image whose numbers were edited is a
  well-formed structure with wrong numbers. A checksum is what detects that.
* **Verified means verified completely**, before the program sees the first
  element.
* **An image says nothing about its type.** Both sides have to agree on it.
* **Bytes behind a live structure are never writable.** `bytes_of` gives a
  read-only view for that reason: a write through it could forge a link.
* **Some types have no image**: those that hold plain references, slices,
  pool-relative links or `linear` values. The frame of a coroutine can be
  written and not loaded, since no check of its bytes could establish what its
  body knows about them.

## A verified view

`from_bytes` copies the image into the result. A program that serves queries
from a large image therefore holds the bytes twice until it drops the buffer,
and pays for the copy and for touching new pages.
[goose#221](https://github.com/aardappel/goose/issues/221) measures this for
an index of source code symbols. With a 39 MB image, serving one query peaks
at 116 MB of memory, against 44 MB for a Rust program that maps the file and
validates it in place, and loading with a warm cache takes 134 ms against 5
ms. The walk of the verifier runs at about 1 GB/s and is not the problem.

The proposal is a sibling that verifies and returns a view (not an existing
builtin):

```goose
fn view_bytes<T[>..]>(bytes: const u8[:]) -> const T[:], bool
```

It has the same framing and the same verifier, and copies nothing. The result
is read-only and rooted at the root of `bytes`, so the existing rules keep it
from outliving them. Goose's layouts are packed, so there is no alignment to
fix. An index type in the elements can be checked against its global array as
`from_bytes` does, because that array never shrinks.

**The bytes have to be frozen, not only viewed read-only.** This is the part
that needs a design. A `const u8[:]` promises that nothing writes *through
it*. The array it views may still change:

```goose
var a: u8[>..] = [1, 2, 3];
let s: const u8[:] = a[..];
a[0] = 9;
print(s[0]);              // 9
```

A write to `a` after the verification could turn a verified link into an
arbitrary offset. So the condition is about the root: the bytes have to be in
storage that nothing can write while the view lives. A variable of a `const`
type is such storage: for `let image: const u8[>..] = load(path);`, both
`image[0] = 9` and `image.push(1)` are errors today. Static data is another.
The simple rule is that `view_bytes` takes only a slice whose root is known to
be one of these. Whether that can be expressed without making such programs
awkward to write is open. A less strict rule, that the root is not written
*while a view is used*, would accept more programs, and the checker would have
to treat every store to a `u8` array as it treats a shrink.

A verified view is also what a mapped file would need, but the two are
separate. Where mapped bytes live and who ends their lifetime is discussed in
[owning_dynamic_data.md](owning_dynamic_data.md) (views of foreign bytes).
Indices that point into another *view*, rather than into a global array, would
be a further feature and are left out.

Tests would be those of `from_bytes`, plus every way to write to the bytes
while a view lives: through the variable, a reference to it, a callee, a
nested function and a second slice. The measure is the peak and resident
memory and the load time of the program in goose#221.

## Loading a file in place

One of the two copies in memory is the buffer that the file is read into. An
operation that reads an image straight into the storage of the result and
verifies it there needs no buffer, and has no question of frozen bytes,
because the result is an ordinary array of its own. The author of goose#221
reports a local experiment with such a `from_file<T[>..]>(path, at)`: on the
same image, the peak fell from 116 to 78 MiB and the load from 143 to 79 ms.

If the verification fails, the bytes are already in the destination's storage,
so the array's length may only be set after the check, and nothing may see the
array before that. The open question is where the operation belongs: a builtin
that opens files, or a builtin that verifies bytes already appended to the
storage of the result, with the reading left to the library.

`read_file` itself already reads a large file directly into the array that it
appends to, except for the first 64 KB.

## Links into fields of elements

A self-relative link may point into an element, such as an `i64&<u16>` at a
field of a neighbor. `to_bytes` writes such a structure, and `from_bytes`
refuses its type:

```text
from_bytes<E[>..]> has no verifier: i64&<u16>? points at i64, not at an
element of the array or one of its variants
```

To support it, the first pass over the image would record, for each *pointee
type*, every offset at which a value of that type is stored, and the check of
a link would consult the record for its own pointee type. This has three
costs. There would be one bitmap for each distinct pointee type, where one is
enough today. Elements of a fixed size would lose their fast path, which needs
no bitmap because an element start is a multiple of the size. And the valid
offsets would no longer follow from the type alone, as soon as a limited
array's length or an enum's tag decides which fields are present.

Without it, a link to the element, with the field chosen by the code that
follows it, is the way to write such a structure.

## Fixed and limited destinations

`from_bytes` builds the kinds of array whose contents are a run of elements
and a count: `T[>..]`, `T[>..<]` and the `T[]` family.

```text
from_bytes builds a resizable or variable array (T[>..], T[>..<], T[]), not
i64[3]
```

A fixed or limited array would have to reject an image whose count does not
match, or does not fit, a capacity that the image does not record. Its result
is also a fixed-size C value, and not something built on a data stack, which
is a separate path in the code generator. Today a program loads a `T[]` and
copies its elements after checking the length.

A `T[>..<]` whose elements hold links is refused for another reason, which
would not go away: a shrink of the result would free elements that its own
links still name. Load it as a `T[>..]`.

## Structures through queues

A message in a queue, and an argument of a worker, has to be flat, which
excludes a tree of self-relative links:

```text
queue elements must be flat (§11.2), not N[>..]
```

The image is flat, so a program sends that:

```goose
qput(tree.to_bytes());
let received, ok = from_bytes<Node[>..]>(qget<u8[>..]>());
```

This verifies bytes that never left the program. Accepting the structure
itself (item 9 of the spec's [Appendix
B](../goose_spec.md#appendix-b-todo--open-items)) would be a convenience and
save the walk. The queue would copy the elements as it copies those of any
array, and the copy is sound where every link's target is part of what is
copied. That is the question of
[relative_references.md](relative_references.md) (copying whole regions), and
the two should have one answer.

## Several arrays that belong together

An image is one array. A program state is usually several, and the pieces for
that exist: `to_bytes(a, out)` appends one image after another to a buffer,
and `format_uleb` and `parse_uleb` write and read the length in front of each,
so that a reader can find where one ends. What is missing:

* **Links between arrays.** A pool-relative link is measured from a global
  array, and its type has no image. Checking it like an index type is
  discussed in [relative_references.md](relative_references.md) (images of
  pool-relative structures).
* **Owners.** A root struct has no image, only its fields do. A pool's image
  holds its items and not its freelist, so a loaded pool has every slot in
  use. [root_structs.md](root_structs.md) (snapshots of owners) covers what a
  library can do about it, and what only the compiler can.

A **container format**, with a magic number, a version, the identity of the
type and a checksum, is deliberately not part of the language. The length
prefix is the one piece of metadata that every use needs.

## Limits of size and host

* **The bitmap's ceiling.** For elements of variable size, the verifier marks
  the start of each element in a bitmap of one bit per byte of the image, on
  one scratch data stack. The largest image it accepts is therefore eight
  times a stack's reservation, 16 GB by default. A larger one is refused with
  `false`. Images of fixed-size elements have no such limit. An array of
  offsets, searched for each link, would remove the ceiling. It takes 8 bytes
  for each element, which is more than the bitmap for elements under 64 bytes,
  and makes each check O(log n). `goose --stack-reserve` raises the ceiling.
* **Big-endian hosts.** An image is little-endian by definition, and the
  builtins abort on a host that is not. No supported target is big-endian. A
  port would have to convert each value on the way in and out, with code
  generated from the element's layout, or prove that an image never leaves the
  program.

## What was considered and not chosen

* **Loading without a check** would have made `from_bytes` the one operation
  that can produce a wild reference. FlatBuffers has the same need, and
  verifies its buffers for the same reason.
* **Verifying a part at a time**, each segment on first use, was suggested in
  goose#221 for very large images, where it lowered the peak memory of a
  selective query further. An array would then no longer be verified because
  it exists. A program gets the same effect by saving each segment as an image
  of its own and loading it when it is first needed.
* **Recording the type in the image** was left to container formats, as
  described above.
