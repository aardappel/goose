# Independently owned dynamic data

<details>
<summary>Table of contents</summary>

- [What Goose has today](#what-goose-has-today)
  - [Documents as runs in a slice pool](#documents-as-runs-in-a-slice-pool)
  - [What the slice pool costs](#what-the-slice-pool-costs)
  - [Other representations](#other-representations)
- [Extending slice pools](#extending-slice-pools)
- [Bounded independent dynamic stacks](#bounded-independent-dynamic-stacks)
- [Memory that the program does not own](#memory-that-the-program-does-not-own)
  - [Opaque handles](#opaque-handles)
  - [Views of foreign bytes](#views-of-foreign-bytes)
- [Measuring](#measuring)
- [What was considered and not chosen](#what-was-considered-and-not-chosen)

</details>

A program may need a number of buffers known only at run time, each of which
grows on its own and gives back its memory on its own, in any order. The open
documents of an editor are the example used here. Goose expresses this today
with the standard library's `slice_pool<T>`, and this note shows how, and what
it costs. The rest of the note is about what could be added: small extensions
of the pool, a container in which every element has a data stack of its own,
and access to memory that belongs to somebody else, such as a mapped file. The
pool's operations are documented in the [standard library
documentation](../stdlib.md#slice_pool).

## What Goose has today

In C++ the core of such an editor could be:

```cpp
struct Document { std::vector<std::byte> text; };
std::unordered_map<DocumentId, std::unique_ptr<Document>> open;
```

and in Rust a `HashMap<DocumentId, Document>` with
`Document { text: Vec<u8> }`. The difficulty is not the list but the order of
events: open A (1 MB), open B (20 MB), append 5 MB to A, close A while B stays
open, open C (2 MB), grow B, close C. Allocation and release interleave, so no
order of data stacks fits. An array cannot contain resizable elements either
(spec [§3.4](../goose_spec.md#34-placement-rules-what-may-contain-what)):

```text
array elements may not be resizable: u8[>..]
```

### Documents as runs in a slice pool

A document is a descriptor in a `slot_pool`, and its text is one run of bytes
in a `slice_pool<u8>`. The open documents are a list of links into the
descriptor pool:

```goose
import slice_pool;
import slot_pool;

struct Document { id: u64, text: u8[:] }   // the document's current run of bytes

var docs = slot_pool<Document> {};
var bytes = slice_pool<u8> {};
var open: Document&<u32 in docs.items>?[>..] = [];   // in tab order; pruned elsewhere

fn open_doc(id: u64, size: i64) -> Document& {
    let d .= docs.alloc_ref(Document { id: id, text: bytes.alloc_slice(size) });
    open.push(d);
    return d;
}

fn grow(d: Document&, extra: i64) {
    d.text = bytes.realloc_slice(d.text, d.text.len + extra);
}

fn close(d: Document&) {
    bytes.free_slice(d.text);
    docs.free(docs.items.index_of(d));
}
```

`alloc_slice` places a run in the first free span, in index order, that can
hold it, or else at the end of the array. `realloc_slice` grows a run in place
where the run ends the array or free elements follow it, and otherwise moves
it. `free_slice` merges a run with the free spans beside it. In the sequence
above, A and B are placed end to end, so appending to A copies A's megabyte to
the end of the array, and growing B copies its 20 MB unless the free megabyte
in front of it is enough.

Views keep the pool's reuse semantics (spec
[§9.4](../goose_spec.md#94-type-safe-reuse-and-stale-references)). A slice or
byte reference taken before a move or a close keeps its original range, and
reads whatever bytes a later allocation puts there. It never reaches outside
the array. Editing code therefore reads the document's `text` again after
anything that can grow or close it, and keeps cursors as offsets. A link in
the tab list outlives its document's close in the same way.

The pools also give out [linear handles](../reference.md#linear-handles). With
`text: linear u8[:]` in the descriptor, and `take_slice`, `resize` and
`release` in place of the calls above, the compiler refuses a program that
closes a document without releasing its text, or releases it twice.
[Sample 33](../../samples/33_linear_handles.goose) is a server with such
buffers.

### What the slice pool costs

* **One reservation for all documents.** The pool is one grow-only array on
  one data stack, so all documents together are capped by that stack's
  reservation, 2 GB by default. `goose --stack-reserve` changes it, for all
  stacks of the program at once ([command line](../command_line.md)).
  Exceeding it aborts.
* **The array never shrinks.** The runs of closed documents are reused, and
  the array keeps its highest length. For a `u8` pool, `trim` returns the
  pages of free runs to the operating system when the program asks. For other
  element types they stay committed.
* **A move copies.** Growth that cannot happen in place is O(current length),
  and a document grown in small steps while another follows it can be copied
  at each step. Whether to grow by a factor is up to the caller.
* **Fragmentation.** Enough free elements in total do not guarantee a free run
  of the needed size. In that case the array grows. The pool uses first fit,
  which was faster than best fit in every measurement. Best fit's array was
  at most 12% smaller, on buffers grown a step at a time, and larger on mixed
  sizes.
* **Element types.** Elements are fixed-size, and `realloc_slice` rejects
  element types that hold self-relative references, because after a copy their
  offsets would still be measured from the old place.
* **Per-operation cost.** Placement, growth and release each walk a tree of
  the free spans, so their cost grows with the logarithm of the number of
  runs that are free at one time. A slice that the checker cannot show to be
  the pool's is checked when the call runs, which is a few compares.

### Other representations

| Approach | Where it fits |
|---|---|
| Inline limited arrays, `u8[..MAX]`, in the slots of a `slot_pool` | A real and small bound. Nothing is ever copied or fragmented, and each document is one fixed slot. Every slot pays the full capacity, and a document cannot exceed it. |
| Fixed-size chunks in a `slot_pool`, linked by indices or relative references, possibly as a rope or piece table | Very large documents, or frequent inserts in the middle, which a contiguous run copies on every move. Chunks never move, so references into them stay current, growth copies at most a chunk, and fragmentation is bounded by the chunk size. It needs chunk addressing, iteration across chunks and a policy for stale slots, which a library could hide. |
| A worker owning each document | Document actors that are wanted anyway. The memory is reclaimed when the worker exits, at the cost of a message protocol, an OS thread per document and copying whatever crosses a queue. |
| Foreign storage | Memory the program does not own, reached through [functions and handles](#memory-that-the-program-does-not-own). |

## Extending slice pools

Each of these addresses one of the costs above, and none depends on another.

* **`trim` for more element types.** A page inside a free span is discarded
  and reads back as zeros. Stale views may still read it, so this is sound
  only where all-zero bytes are a valid element: fixed-size types with no
  index or bound type and no non-optional reference. An optional reference
  reads zero as null. A non-optional self-relative one has no null, and offset
  zero is the address of its own field, so a zeroed one would refer to its own
  offset as a `T`. The runtime function already takes the element size as a
  parameter. What is missing is a way for the library to state the condition,
  such as a query to use in a `const assert`.
* **A slice type that names its pool**, `u8[: in bytes.items]` (not valid
  syntax today), as `T&<u32 in pool.items>` does for a reference. A slice read
  out of a `Document` can point into any global that holds a `u8`, as far as
  the checker knows, so the pool checks it at run time. With the pool in the
  type the check would be static, and storing a run of another pool would be
  an error where it happens. [ownership.md](ownership.md) and
  [local_index_types.md](local_index_types.md) come to the same idea for a
  plain reference, `T& in pool.items`, from the side of stored handles.
* **Allocation that can fail.** A form of `alloc_slice` and `realloc_slice`
  that reports a run the reservation cannot hold instead of aborting, and
  leaves the original run intact. An editor can then refuse to open a file.
* **A reservation per pool.** A program with one large pool and fifty small
  arrays has to give all of them the large pool's reservation. A size on the
  declaration, or a pool on a stack as described in the next section, would
  separate them.
* **Moving runs that hold self-relative references.** Such a run can move if
  every link in it stays inside it. The checker does not track the region that
  a link ranges over ([relative_references.md](relative_references.md), copies
  of whole regions).

## Bounded independent dynamic stacks

This is the "dynamic stacks" of spec
[§11.4](../goose_spec.md#114-dynamic-stacks-future): a collection, sized at
run time, in which each element owns an independently growing stack. In other
words, a resizable array of resizable arrays. It would remove what a pool
cannot: addresses that change during growth, copies, fragmentation shared by
all documents, and one reservation for all of them. It needs a new owning
container, since the placement rules count stacks when the program is
compiled. The descriptor table could grow or reuse slots, while the elements'
storage stays in separately reserved regions of address space.

The design starts from a budget of virtual address space, since a 64-bit
pointer does not mean 2^64 usable bytes. A program reserves the budget before
the collection accepts work, and a failure to get it is reported then. With
usable capacity `R` per stack, guard space `G`, descriptor space `H` and
reserved budget `B`, the number of stacks `N` must satisfy
`N * (R + G) + H <= B`. This bounds all stacks that use the budget, not each
container separately. Stacks for undo history or tokens count too.

An editor could choose at most 256 open documents, each with a ceiling of 1
GiB of text. That takes about 256 GiB of reserved address space plus guards
and metadata, not 256 GiB of memory, and works only on a target where that
reservation can be guaranteed. It is a reasonable trade for a bounded number
of large buffers. Many small buffers belong in a slice pool.
[nested_growth.md](nested_growth.md) reaches the same conclusion for trees
made of many small containers.

* **Opening and growing.** Opening document 257 returns an error that the
  editor can show its user, and growth beyond a document's ceiling fails
  before it changes the contents. The bounds are known, so both are explicit
  checks and not a fault in a guard region. Reserving address space does not
  guarantee physical memory, so what happens when a commit fails has to be
  defined separately.
* **Stable data, movable owners.** Growth inside a stack's reservation keeps
  the addresses of its elements. Moving an owning descriptor, or growing the
  outer table, does not move that data. An index into the outer table is not a
  permanent identity of a document if slots are reused, so a program needs a
  stable handle or another policy.
* **Reference safety.** Closing a document releases its storage, unlike in a
  slice pool, so it must be refused while a reference or slice into it can
  still be used. The checker has to track the lifetime of an inner owner, not
  only that of the outer table. A conservative first design gives access
  through scoped borrows of a document handle. Borrowing the whole collection
  is simpler, but then no document can close while another one is in use. A
  borrow per document needs further design. A generation check on a handle
  prevents the use of a stale handle, and does not protect a slice that
  escaped.
* **Release.** Closing a document decommits its pages and recycles its region,
  independently of other documents and without copying any of them. The
  address range stays reserved until the collection or the budget ends, so its
  reuse is guaranteed.

The two containers can be combined: a stack from the budget can back a slice
pool of its own, for example one for each class of document.

Open questions are whether a budget is per stack or pooled, what the rules are
for transferring an owning descriptor, and how much lifetime precision per
document the checker can give without APIs that are heavy with annotations.
The limits on size and count are part of the contract of such a container. The
checker work is worth doing only where measurements of slice pools show that
copies, retained memory or the reservation matter.

## Memory that the program does not own

### Opaque handles

A native object such as a GPU buffer, a window or a database connection is
held as a value that a binding gives out. Goose programs use a struct with one
integer for this, so that two kinds of handle are two types, and can make the
handle `linear`, so that the compiler checks that it is released once on every
path:

```goose
struct Mapping { id: u64 }

extern fn map_open(path: const u8[:]) -> linear Mapping;
extern fn map_len(m: Mapping) -> i64;
extern fn map_read(m: Mapping, at: i64, out: u8[>..]&);
extern fn map_close(m: linear Mapping);

fn main() {
    let m = map_open("x.bin");
    defer map_close(m);
    print(map_len(m));
}
```

A linear handle cannot be made up either: `map_close(Mapping { 7 })` is an
error, because only a function that returns a `linear` value begins the
obligation. What cleanup at a scope exit without a `defer` would mean is a
question of [scope_exit_cleanup.md](scope_exit_cleanup.md) and
[ownership.md](ownership.md).

What is left is **opacity**. Any code can read the integer in a handle,
compute with it and build another handle from the result, and a function that
takes a plain `Mapping`, such as `map_len`, accepts it. The binding then has
to validate what it is given, or trust the program. A `resource<U>` type, with
`U` a tag chosen by the binding, was one design: a fixed-size value that can
be copied, stored and passed on, and that has no fields, no arithmetic and no
conversion to or from an integer. A smaller one is a struct whose fields only
the binding's functions can read or write, which is the same feature that
library containers need for their bookkeeping
([root_structs.md](root_structs.md), protecting a library's bookkeeping).

### Views of foreign bytes

A binding can copy bytes from C into a Goose builder, as `map_read` does
above. It cannot give a program a slice of memory that Goose did not allocate:

```text
extern fn map_view cannot return const u8[:]: nested references and slices do
not cross
```

The case where this matters is a large read-only file. A program that loads an
index with `read_file` and `from_bytes` holds two copies of it for a moment,
and pays for reading and copying all of it, where a mapped file is paged in as
it is used. [goose#221](https://github.com/aardappel/goose/issues/221) has a
comparison for an index of source code symbols: serving one query on a 39 MB
image took a peak of 116 MB with Goose, and 44 MB for a Rust program that maps
the file. Loading took 134 ms against 5 ms with a warm cache. The verified
view that such a program needs on top of the bytes is a topic of
[serialization.md](serialization.md) (a verified view). This section is about
where the bytes are.

* **Whose lifetime.** Every slice has a root whose lifetime the checker knows.
  Foreign bytes have none. An explicit unmap while a view exists is a use
  after free, which Goose rules out everywhere else, and an unmap at a scope
  exit is a destructor, which Goose does not have.
* **A mapping as a data stack.** If the file is mapped into the region of a
  data stack, the result is an ordinary array with an ordinary root, and is
  released like any other. The compiler has to know about such an array, whose
  region has the file's size rather than the program's stack size and is
  created at run time. On Windows, mapping a file into a reserved range needs
  the stacks to be reserved in another way (as placeholders), which changes
  the runtime for every stack.
* **A slice type for external memory.** The other direction is a special kind
  of `T[:]` whose lifetime comes from the external function that made it, with
  the checker tying the views to the value that owns the mapping. This may be
  the easier path, and has not been designed.
* **A mapping is not a snapshot.** On Linux and macOS another process can
  write to a mapped file, or truncate it, which changes bytes that were
  verified or makes reading them fault. Windows can refuse shared writing.
  Rust's usual answer is that the mapping function is `unsafe`, and Goose has
  no such escape.

## Measuring

[goose#191](https://github.com/aardappel/goose/issues/191) ran an editor's
sequence against a `slice_pool<u8>` on Windows and Linux: up to 64 buffers,
20,000 random steps that open, grow and close them, 120 to 125 MiB live at the
peak, and at the end all but the four newest closed. On Windows the working
set stayed at 163 to 169 MiB after the closes, with at most 5.5 MiB live,
where the same trace replayed with `malloc` ended at 5 to 11 MiB. That is what
`trim` is for. In a separate test, freeing and trimming 64 MiB took the
working set from 68 to 4 MiB. The runs that moved copied 6.3 to 6.6 GiB in
total, and growing a buffer still took a fifth of the time it took with
`malloc`.

A case for independent stacks should start from the same kind of trace and
report live bytes, the array's highest length, committed bytes, copied bytes
and latency separately. It should include repeated growth and release that
fragments the pool, a document that outgrows the reservation, and old views
that are read after a move, a close and a reuse. For the new container it also
has to cover the document past the limit, one that exceeds its ceiling, and a
reference held across a close. Foreign memory is measured by peak and resident
memory and by load time, with a warm and with a cold file cache.

## What was considered and not chosen

Before the library had slice pools, programs had other ways to keep
independent buffers, all with a larger cost: append-only byte storage with
offsets per document, which keeps the whole history of edits until it is
reset; one grow-shrink buffer with the application shifting its contents; and
arrays of run-time capacity, `u8[..]`, which can neither grow nor live in a
slot. The pool replaces them.

An allocator behind opaque handles, with functions to resize, read and write a
native buffer, was also a candidate for the editor's documents. With slice
pools it is only of interest for memory that belongs to somebody else, since a
program gives up indexing, slices and references by using it.
