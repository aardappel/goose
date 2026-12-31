# Trees in one array versus pools of linked nodes

A type may hold values of itself, which makes a value of it a whole tree in one
run of bytes, built in place by a recursive function
([spec §3.4](../docs/goose_spec.md#34-placement-rules-what-may-contain-what)).
These programs measure that form against the ones Goose programs could use
without it. What was learned from writing them, and the limits of the form, are
in the [design note](../docs/design/nested_growth.md).

| Program | Input | Phases |
|---|---|---|
| `json` | 40000 records with their members in varying order, some left out | parse; visit every value (walk); find `address.zip` and `grid` in each record (lookup); copy the document without one member (filter) |
| `sexp` | 100000 S-expressions, 4 deep | parse; walk |
| `expr` | 60000 lines of infix arithmetic | parse; evaluate |
| `calc` | 40000 prefix expressions of `+`, `-`, `*`, digits and `x`, up to 7 deep | parse; evaluate; write the derivative of each by `x`; evaluate those |
| `quad` | 400000 points in a quadtree with 8 to a leaf | build; 20000 range queries |
| `trie` | the distinct words among 150000 | build; look up |
| `trees` | complete binary trees, 20 deep | build; walk |

Each has a **nested** form, in which a node has an array of its children, and a
**linked** one: a node in a grow-only pool with 4-byte relative links, to its
first child and next sibling or to its two children, built by the same algorithm.
Where a node has a fixed number of children there is a **direct** form too, with
each of them as a field (`Bin { op: u8, l: Expr.., r: Expr.. }`). Two have
another. **std** is `json::parse` of the standard library,
which makes the same nodes as the linked form with a loop and a stack of its own
in place of recursion. **flat** is a quadtree written by hand as one array of
fixed-size nodes in depth-first order, each with the index at which its subtree
ends, queried by a loop.

## Results

Ryzen 9 9950X3D, Windows 11, `goose build` with its default options. Times are
of the nested form, and the other columns are times and sizes relative to it:
above 1, the nested form is the faster or smaller one.

| Program | Phase | nested, clang 22 | linked | others | nested, MSVC 19.51 | linked | others |
|---|---|---:|---:|---:|---:|---:|---:|
| `json` | parse | 8.76 ms | 1.03 | std 1.00 | 12.06 ms | 1.24 | std 0.77 |
| | walk | 3.96 ms | 0.90 | std 0.92 | 3.66 ms | 0.97 | std 0.96 |
| | lookup | 1.42 ms | 2.00 | std 2.06 | 1.56 ms | 2.26 | std 2.30 |
| | filter | 3.84 ms | 0.82 | std 0.82 | 4.24 ms | 1.15 | std 1.15 |
| | bytes | 16.33 MB | 2.93 | std 2.93 | | | |
| `sexp` | parse | 78.0 ms | 1.08 | | 85.8 ms | 1.01 | |
| | walk | 51.0 ms | 1.26 | | 56.3 ms | 1.19 | |
| | bytes | 51.72 MB | 1.56 | | | | |
| `expr` | parse | 36.1 ms | 1.02 | | 41.1 ms | 0.95 | |
| | evaluate | 32.4 ms | 1.00 | | 30.2 ms | 0.97 | |
| | bytes | 32.88 MB | 1.20 | | | | |
| `calc` | parse | 7.87 ms | 1.05 | direct 1.01 | | | |
| | evaluate | 12.4 ms | 1.13 | direct 1.03 | | | |
| | derive | 17.4 ms | 1.72 | direct 0.90 | | | |
| | evaluate those | 35.1 ms | 1.15 | direct 0.91 | | | |
| | bytes | 52.95 MB | 1.24 | direct 0.92 | | | |
| `quad` | build | 18.2 ms | 1.00 | flat 1.01, direct 0.99 | 19.3 ms | 0.98 | flat 0.98 |
| | query | 13.0 ms | 1.08 | flat 0.65, direct 1.02 | 13.4 ms | 0.94 | flat 0.66 |
| | bytes | 4.73 MB | 1.43 | flat 1.35, direct 0.99 | | | |
| `trie` | build | 2.19 ms | 1.02 | | 2.01 ms | 1.07 | |
| | look up | 18.7 ms | 1.21 | | 19.3 ms | 1.21 | |
| | bytes | 2.46 MB | 1.43 | | | | |
| `trees` | build | 1.02 ms | 1.47 | direct 0.96 | 1.07 ms | 1.45 | |
| | walk | 2.07 ms | 0.62 | direct 0.62 | 2.04 ms | 0.67 | |
| | bytes | 10.49 MB | 1.60 | direct 0.60 | | | |

The sizes use the current layout. The timings for `sexp` and `expr` used
eight bytes for the subtree size following each varint count. That size
now occupies four bytes.
The JSON walk and filter timings predate including object counts in the
checksum and updating them in the filtered copy.

The direct forms and all of `calc` were timed with clang only, as the median of
three processes, on a machine with other work going on. Runs of one program
differed by up to 30% there, so only the large differences in those say anything:
`derive` against the linked form, and the walk of `trees`.

* **Building** is at parity where the work is in reading the input or sorting
  the points, and half as fast again where there is nothing but the building
  (`trees`): both forms write each node once, and the nested one has less to
  write.
* **Children as fields** take the count and the loop out of a node, which is what
  a node with nothing else in it consists of: `trees` is walked in two thirds of
  the time, as fast as by links, and takes 40% less memory. Where a node has more
  to it (`calc`, `quad`) there is little or no difference in speed, and it is the
  source that gains.
* **Rewriting** a tree into another (`derive`) is where the linked form does worst:
  it copies a subtree that stays node by node, and the others in one piece.
* **Size** drops by 17% in `expr` and up to 66% in `json`. The linked `expr` has
  a node for each operator, while the nested one has a level of nesting for each
  level of precedence, which a lone operand is wrapped in too.
  The linked JSON nodes are `json::Node`, 48 bytes each, whose strings are slices
  of the text; that has to stay in memory and is not counted.
* **Going past subtrees** is what the nested form is best at: `lookup` reads the
  keys of one level, which lie next to each other's sizes.
* **Full walks** depend on what is in a node. Links laid down in the order of the
  walk are followed as fast as bytes are read, and a step past an inline element
  has to find out its size from its tag. The nested form wins where text and
  numbers are inline (`sexp`), and loses on nodes that hold nothing (`trees`).
* **Queries that prune** pay for recursion, a call for each node visited. That is
  what the loop over the flat array saves.
* **The std parser** beats both recursive ones under MSVC, which makes more of
  its one loop than of the recursion. Clang makes no difference between them.

## Reproduce

```text
python bench/nested_growth.py --exe build/Release/goose.exe --cc clang --affinity 0xff0000
```

`--cc cl` gives the MSVC columns. Each program runs a phase 15 times and keeps
the fastest run, and the figure is the median of five processes. All forms of a
program must compute the same results. The samples go to `results.json` under
`build/nested-growth-bench` (or `--out`).
