// A function inlined with its nested function left a call passes its own
// copies of what the nested one captures: here `c` is `ctx` in the call the
// initializer makes, which is not inlined, and `alt` in the inlined copy, so
// the nested body's index keeps its check.
import std;

root struct Ctx { nodes: i64[>..] = [], n: i64 = 0 }
var ctx = Ctx { .. };
var alt = Ctx { .. };
type Id = u32 in ctx.nodes;
type AltId = u32 in alt.nodes;

fn seed() -> Id {
    for q in 5 { ctx.nodes.push(q + 10); }
    return 4 as Id;
}

fn outer(c: Ctx&, i: Id) -> i64 {
    let xs: i64[>..]& = c.nodes;
    recursive fn inner(k: i64) -> i64 {
        if k > 0 { return inner(k - 1) + inner(k - 2) + 1; }
        return c.nodes[i] + xs[i];                                  // bce:keep
    }
    return inner(2);
}

var early: i64 = outer(ctx, seed());

fn main() {
    print(early);
    for q in 2 { alt.nodes.push(q); }
    for q in 2 { print(outer(alt, (q * 4) as Id)); }
}
