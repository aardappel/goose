// Optional index types (§3.11) in the rest of the language: constant tables,
// enum payloads, generics, the dictionary, lanes, threads and blocks.
import std;
import dictionary;
struct Node { value: i32, next: u32 in? nodes }
var nodes: Node[>..] = [];
type NodeId = u32 in nodes;
type MaybeNode = u32 in? nodes;
type Wide = u64 in? nodes;
const NONE: MaybeNode = null;
const FIXED: i32[4] = [5, 6, 7, 8];
type F = u8 in FIXED;
type MF = u8 in? FIXED;
const TABLE: MF[4] = [null, 2 as F, null, 0 as F];
var filled: MF[6] = [null; 6];
enum Shape { Dot { at: MaybeNode }, Pair { a: MaybeNode, b: NodeId }, None }
struct Deep { s: Shape, n: MaybeNode[2], w: Wide }

fn add(v: i32) -> NodeId { nodes.push(Node { value: v, next: null }); return (nodes.len - 1) as NodeId; }

fn use_default<T>() -> T { return default<T>(); }
fn maxcount<T>(xs: T[:], x: T) -> i64 { var n = 0; for y in xs { if y == x { n++; } } return n; }

// The first call finds none and makes one: assigning an index narrows.
fn ensure(m: MaybeNode) -> i64 {
    var id = m;
    if !id { id = add(42); }
    return nodes[id as NodeId].value;
}
fn assigned() -> i64 { var id: MaybeNode = null; id = add(43); return nodes[id].value; }

fn lanes(xs: MaybeNode[:], out: i64[>..]&) {
    out.resize(xs.len, 0);
    simd for i in xs.len { let m = xs[i]; out[i] = if m { nodes[m].value } else { -1 }; }
}
fn lanes2(xs: MaybeNode[:], ys: distinct MaybeNode[>..]&) {
    ys.resize(xs.len, null);
    simd for i in xs.len { ys[i] = xs[i]; }
}
fn pars(xs: MaybeNode[:], out: i64[>..]&) {
    out.resize(xs.len, 0);
    par for i in xs.len { let m = xs[i]; if m { out[i] = nodes[m].value; } else { out[i] = -1; } }
}

fn main() {
    let a = add(10); let b = add(20); let c = add(30);
    print(NONE, " ", TABLE, " ", filled);
    var sum = 0;
    for m in TABLE { if m { sum += FIXED[m]; } }
    print(sum);
    let d = Deep { s: Shape.Pair { a: null, b: b }, n: [a, null], w: c };
    print(d);
    var e = d;
    print(e == d); e.n[1] = b; print(e == d); e.w = null; print(e);
    match e.s { Pair p => print(p.a == null, " ", nodes[p.b].value), _ => {} }
    print(use_default<Deep>());
    let list: MaybeNode[5] = [a, null, b, null, a];
    print(maxcount(list, null), " ", maxcount(list, a), " ", maxcount<MaybeNode>(list, b));
    print(ensure(null), " ", ensure(a), " ", assigned());
    var out: i64[>..] = [];
    lanes(list, out); print(out);
    pars(list, out); print(out);
    var ys: MaybeNode[>..] = [];
    lanes2(list, ys); print(ys);
    var dict: dictionary<i64, MaybeNode> = dictionary<i64, MaybeNode> {};
    dict.insert(3, b); dict.insert(4, null);
    let hit .= dict.get(3); if hit { print(hit); }
    let hit2 .= dict.get(4); if hit2 { print(hit2, " ", hit2 == null); }
    let hit3 .= dict.get(5); print(hit3 == null);
    // `NodeId?` is still an optional reference to a NodeId.
    var slot = b;
    let r: NodeId? = slot;
    if r { print(nodes[r].value); r = a; print(slot); }
    // A block and a nested function see and end the narrowing.
    var m: MaybeNode = a;
    var hits = 0;
    if m { 3.each_n() { hits += nodes[m].value; }; print(hits); }
    fn drop() { m = null; }
    drop();
    print(m);
    m = block { break b; };
    var values: i32[32] = [0; 32];
    par for i in values.len { values[i] = nodes[m].value; }
    for v in values { assert(v == 20); }
    let w: Wide = b; if w { print(nodes[w].value, " ", w as u32); }
    let text = str(w, " ", e.w); print(text);
    var small: u8[..16] = []; small.format(e.w, "/", w); print(small);
    for i in 0..3 { let k: MaybeNode = if i == 1 { null } else { a }; print(k == a, " ", if k { nodes[k].value } else { 0 }); }
}
fn each_n<F>(n: i64) { for i in n { F(); } }
