// An index type names a global array, and a reference that is that array, or
// the root owning it, wherever it is bound has the array's length: a value of
// the type indexes through it unchecked in a function that stays a call too.
// The functions are `recursive` so that none is inlined.
import std;

struct Node { val: i64, next: u32 in? ctx.nodes }
root struct Ctx { nodes: Node[>..] = [], order: (u32 in ctx.nodes)[>..] = [], n: i64 = 0 }
var ctx = Ctx { .. };
var cells: i64[>..] = [];
type Id = u32 in ctx.nodes;
type Cell = u32 in cells;

// A library's own, generic over its ids: each owner has a type of its own.
root struct Graph<Id> { vals: i64[>..] = [], order: Id[>..] = [] }
var a = Graph<u32 in a.vals> { .. };
var b = Graph<u32 in b.vals> { .. };

recursive fn total<I>(g: Graph<I>&) -> i64 {
    var s = 0;
    for i in g.order { s += g.vals[i]; }                            // bce:elide
    return s;
}

recursive fn direct(c: Ctx&, i: Id) -> i64 { return c.nodes[i].val; }           // bce:elide
recursive fn constant(c: const Ctx&, i: Id) -> i64 { return c.nodes[i].val; }   // bce:elide
recursive fn component(ns: Node[>..]&, i: Id) -> i64 { return ns[i].val; }      // bce:elide
recursive fn plain(xs: i64[>..]&, i: Cell) -> i64 { return xs[i]; }             // bce:elide
recursive fn forwarded(c: Ctx&, i: Id) -> i64 {
    let d: Ctx& = c;
    let ns: Node[>..]& = d.nodes;
    return direct(d, i) + component(ns, i) + component(c.nodes, i) + ns[i].val;  // bce:elide
}

// Around a cycle that hands its own parameter on.
recursive fn walk(c: Ctx&, i: u32 in? ctx.nodes) -> i64 {
    if i { return c.nodes[i].val + walk(c, c.nodes[i].next); }      // bce:elide
    return 0;
}

// What grows under one name grows under the others.
recursive fn grown(c: Ctx&, xs: i64[>..]&, i: Id) -> i64 {
    ctx.nodes.push(Node { val: 1, next: null });
    c.nodes.push(Node { val: 1, next: null });
    let last = (ctx.nodes.len - 1) as Id;                           // bce:elide
    xs.push(c.nodes[last].val);                                     // bce:elide
    let at = (xs.len - 1) as Cell;                                  // bce:elide
    return c.nodes[i].val + cells[at];                              // bce:elide
}

// In a nested function, and a function value.
recursive fn nested(c: Ctx&, i: Id) -> i64 {
    recursive fn inner(k: i64) -> i64 {
        if k > 0 { return inner(k - 1) + inner(k - 2); }
        return c.nodes[i].val;                                      // bce:elide
    }
    return inner(2);
}
recursive fn with<F>(c: Ctx&) -> i64 { return F(c); }

// An id made from the length read through the reference.
recursive fn add(c: Ctx&, val: i64, next: u32 in? ctx.nodes) -> Id {
    c.nodes.push(Node { val: val, next: next });
    let i = (c.nodes.len - 1) as Id;                                // bce:elide
    c.order.push(i);
    return i;
}

fn main() {
    let first = add(ctx, 3, null);
    let second = add(ctx, 4, first);
    for q in 4 { cells.push(q * 100); }
    for q in 3 { a.vals.push(q); a.order.push(q as (u32 in a.vals)); }
    for q in 2 { b.vals.push(q * 10); b.order.push(q as (u32 in b.vals)); }
    print(total(a), " ", total(b));
    print(direct(ctx, first), " ", constant(ctx, second), " ", component(ctx.nodes, first), " ",
          plain(cells, 2 as Cell), " ", forwarded(ctx, second));
    print(walk(ctx, second), " ", nested(ctx, first), " ", with(ctx) { c => c.nodes[second].val });
    print(grown(ctx, cells, second));
}
