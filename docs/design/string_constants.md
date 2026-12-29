# Read-only data and `const` types

String literals and other static data are read-only, and every thread shares
them. In Goose it is `const` in the type that keeps them from being written.
The rules are in [spec §9.5](../goose_spec.md#95-writability). Little is open:
one restriction on references to slices, and one cost of the design. The rest
of this note records the alternatives.

## What Goose has today

Any type can be `const`. The qualifier is shallow: it says that the value, or
what the reference or slice leads to directly, cannot be written. A string
literal is a `const u8[:]`. The one place where a program has to write the
word is a **slot**, that is a field, an element, a global or an annotated
variable, and it has to only where the slot holds read-only data:

```goose
struct Named { name: const u8[:] }     // may hold a literal
struct Buf { bytes: u8[:] }            // may not: its bytes can be written
```

What is read out of a slot is exactly as writable as the slot's type says.
Parameters and results are generic over constness, so a function that takes
a `u8[:]` accepts both kinds of data, and is an error only for an argument
that is read-only where the function writes. `let` is separate from all this:
it keeps a variable from being assigned and says nothing about its contents.

The other half is that globals belong to a program instance (spec
[§11.2](../goose_spec.md#112-concurrency)). A worker has its own copy of every
global it uses, and the only memory that threads share is literals and `const`
globals, neither of which any program can write.

## A reference to a slice that is read-only

A reference to a slice variable has one writability, for the variable and for
the slice in it. A helper that advances a cursor through a reference
therefore works for a buffer and not for a literal:

```goose
fn skip(p: u8[:]&, n: i64) { p = p[n..]; }   // moves the caller's cursor

fn count(text: u8[:]) -> i64 {
    var cur = text;
    var n = 0;
    while cur.len > 0 { skip(cur, 1); n += 1; }
    return n;
}
```

`count(buffer[..])` compiles. `count("abc")` does not, although `skip` writes
the variable `cur` and no byte of the text. Declaring the parameter as a
writable reference to a read-only slice, `(const u8[:])&`, does not help:

```text
cannot write through this reference: non-writable provenance (§9.5)
```

Two ways around it work: to put the cursor in a struct with a `const u8[:]`
field, and to return the rest of the slice and assign it
(`cur = skipped(cur, 1)`).

The reverse is refused as well. A reference to a slot that may not be
assigned, such as a field of a `const` value, cannot be used to write the
elements of the slice there, although a copy of the slice can.

[Implementation
§10](../implementation.md#10-where-the-compiler-is-more-conservative-than-the-specification)
names one change for each case:

* A writable reference is allowed beside a read-only view of the slice, and a
  store through the reference may put a read-only slice where the view is
  read-only. This makes `count("abc")` compile where the checker has a view
  for the parameter.
* The view is as writable as the slice, whatever the reference is.

Both depend on the checker knowing the slot's slice apart from the reference,
which it already does in part.

## Containers hold one constness

A container's element type is a slot, so a function that *stores* views of its
input has to decide what it stores. `split` returns `const u8[:]` parts, so
that one function serves literals and buffers. The parts of a buffer that the
program owns are then read-only as well, and a program that wants to change
the words of a buffer in place finds their positions instead. In the same way,
a `dictionary<u8[:], V>` cannot be asked for a literal key, and needs to be a
`dictionary<const u8[:], V>`.

This is the cost of having the constness in the type, and C++ has it too.
Avoiding it would need an element type that depends on the constness of an
argument, as a parameter's does. There is no design for that.

## What was considered and not chosen

Before `const` types, any reference that was stored and read back was
writable. A literal stored in a `u8[:]` field could therefore be written
through that field, and a worker could change a literal, or a constant global,
that the other threads were reading. Four remedies were built and compared:

* **A literal as a temporary on a data stack.** Each use of a literal as a
  slice would copy it into a hidden local. This fits the memory model best and
  costs a copy for each use, 40% on a small benchmark of literals. A slice of
  a local cannot be returned, so every function that returns a name for an
  enum value would have stopped compiling. Three of the 25 samples did.
* **Bytes read out of storage are never writable.** This needed no analysis
  and broke no program in the repository. It would have ruled out a struct
  that holds a writable `u8[:]`, because of what some other program might
  store in such a field.
* **Tracking what may point at static data** through every store, call and
  return. It was the most precise, and took about 300 lines at every place
  where the checker handles provenance. Its errors could not say which store
  was to blame, and the first version missed three paths.
* **A copy of static data for each worker.** This cost nothing in the
  language, and kept the rule that storing a reference makes it writable. The
  same idea was adopted for globals.

`const` in the type was chosen because it removes that rule instead of adding
an exception to it. The check is local, and the error names the slot and what
to write there. It took 11 annotations in the tests and samples of the time,
and costs nothing at run time.

Two further ideas were set aside. Placing literals in read-only pages turns an
error at compile time into a crash. It is useful as a second line of defense,
and the generated C does declare them `const`. Keeping workers from reading
globals at all would have excluded what a worker most often needs, a few
constants that describe its task.
