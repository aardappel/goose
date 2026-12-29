// References that are not always the array an index type names: each has
// another array at some call, or may be rebound, and keeps its check.
import std;

root struct Ctx { nodes: i64[>..] = [], n: i64 = 0 }
var ctx = Ctx { .. };
var alt = Ctx { .. };
var cells: i64[>..] = [];
var others: i64[>..] = [];
var picks: i64[>..] = [];
type Id = u32 in ctx.nodes;
type AltId = u32 in alt.nodes;
type Cell = u32 in cells;
type Other = u32 in others;

// Called with either owner, and with either array.
recursive fn either(c: Ctx&, i: Id) -> i64 { return c.nodes[i]; }                // bce:keep
recursive fn array(xs: i64[>..]&, i: Cell) -> i64 { return xs[i]; }              // bce:keep
// Called with one owner, whose ids these are not.
recursive fn mistaken(c: Ctx&, i: AltId) -> i64 { return c.nodes[i]; }           // bce:keep
// Rebound, or possibly so.
recursive fn rebound(var c: Ctx&, o: Ctx&, i: Id) -> i64 {
    c .= o;
    return c.nodes[i];                                                           // bce:keep
}
// One of two.
recursive fn chosen(i: Id, k: i64) -> i64 {
    let c: Ctx& = if k > 0 { alt } else { ctx };
    let xs: i64[>..]& = c.nodes;
    return c.nodes[i] + xs[i];                                                   // bce:keep
}
// A slice has the length it was made with.
recursive fn slice(xs: i64[:], i: Id) -> i64 {
    ctx.nodes.push(1);
    let last = (ctx.nodes.len - 1) as Id;
    if xs.len > 100 { return xs[last]; }                                         // bce:keep
    return xs[i];
}
// A recursive call that passes another array than the first call did.
recursive fn swapped(xs: i64[:], ys: i64[:], i: Cell, k: i64) -> i64 {
    if k == 0 { return xs[i]; }                                                  // bce:keep
    return swapped(ys, xs, i, k - 1) + 1;
}

fn main() {
    for q in 3 { ctx.nodes.push(q); alt.nodes.push(q * 10); cells.push(q * 100); others.push(q * 1000); }
    for q in 3 { picks.push(q); }
    for p in picks {
        let i = p as Id;
        let c = p as Cell;
        print(either(ctx, i), " ", either(alt, i), " ", array(cells, c), " ", array(others, c), " ",
              mistaken(ctx, p as AltId), " ", rebound(ctx, alt, i), " ", chosen(i, p), " ",
              slice(ctx.nodes[..], i), " ", swapped(cells[..], others[..], c, p));
    }
    // Longer than the other array, which only a check can tell.
    cells.push(5);
    print(array(others, picks[2] as Cell), " ", array(cells, (picks[2] + 1) as Cell));
    print(array(others, (picks[2] + 1) as Cell));
}
