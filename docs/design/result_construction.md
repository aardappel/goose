# Results that link into their destination

A function can return a value that holds self-relative links to elements
already in the array that receives it. This note lists the few places where
such a result is still refused. The rules are in spec
[§3.9](../goose_spec.md#39-relative-references) (relative references) and
[§7.3](../goose_spec.md#73-return-values-and-result-placement) (result
placement).

## What Goose has today

```goose
struct Node { value: i64, next: Node&<u32>? }

fn linked(nodes: Node[>..]&, v: i64) -> Node {
    return Node { v, nodes[0] };
}

fn main() {
    var nodes: Node[>..] = [];
    nodes.push(Node { 1, null });
    nodes.push(linked(nodes, 2));      // built in its slot, linked to nodes[0]
}
```

The offset in `next` depends on where the node will be, so the function
constructs the value in the slot that receives it. The checker records that
the result has to be received in the storage its links lead to, and checks
this at every call, through functions that forward the result, trailing
blocks, recursion and nonlocal returns ([implementation
§3.13](../implementation.md#313-relative-references-and-pools)). A result
received anywhere else is an error. This needs no annotation, and it is how a
library function such as `slot_pool`'s `alloc_with` can build an element in
its slot with ordinary code.

Two facts limit what can receive such a result: it is constructed exactly
once, and its bytes cannot be moved afterwards. A result whose links are null,
or lead into the result itself, is free of both limits where all of it moves
together.

## What is still refused

* **A fill value.** `nodes.resize(5, linked(nodes, 3))` constructs one value
  and copies it into every new slot:

  ```text
  a result containing relative links to its destination cannot be a resize fill
  value, which is constructed once and copied
  ```

  Accepting it would mean calling the function once for each slot, which
  changes what `resize` does with a function that has side effects. A loop
  that pushes says the same thing without that question.
* **An appended array.** `nodes.append(pair(nodes))`, where `pair` returns a
  `Node[]` whose elements link into `nodes`, is refused, because the result of
  an argument is a temporary to the checker. An appended array *literal* is
  accepted, `nodes.append([linked(nodes, 2), linked(nodes, 3)])`, as its
  elements are built in their slots. Code generation already builds the
  elements of such a call's result directly at the end of the receiver, so
  what is missing is in the checker: to give the elements the receiver's root
  in the cases where they are built there.
* **A change of representation.** A result may be received as its own type, or
  as the payload of an enum around it. Where the receiver needs another
  representation, such as a length prefix of another width, the bytes would
  move after the links were stored.

The question behind the first and the last, when a value with links may be
copied or moved, is the subject of
[relative_references.md](relative_references.md) (copying whole regions).
