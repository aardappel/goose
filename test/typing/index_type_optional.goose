// Optional index types (§3.11): `u32 in? a` is an index of a or null, and a
// test of a local makes it the index.

import std;

struct Node { value: i32, next: u32 in? nodes }
var nodes: Node[>..] = [];
type NodeId = u32 in nodes;
type MaybeNode = u32 in? nodes;

struct Tree { root: MaybeNode, best: MaybeNode, count: i64 }
const COLORS: i32[3] = [10, 20, 30];
type Color = u8 in COLORS;
type MaybeColor = u8 in? COLORS;
struct Paint { a: MaybeColor, b: MaybeColor = 1 as Color }

fn prepend(value: i32, next: MaybeNode) -> NodeId {
    nodes.push(Node { value, next });
    return (nodes.len - 1) as NodeId;
}

checkfree fn total(list: MaybeNode) -> i64 {
    var sum = 0;
    var at = list;
    while at {
        sum += nodes[at].value;
        at = nodes[at].next;
    }
    return sum;
}

checkfree fn find(list: MaybeNode, value: i32) -> MaybeNode {
    var at = list;
    while at {
        if nodes[at].value == value { return at; }
        at = nodes[at].next;
    }
    return null;
}

// Loops, guards, asserts and the compositions of a test.
checkfree fn narrows(a: MaybeNode, b: MaybeNode) -> i64 {
    var r = 0;
    if a && b { r += nodes[a].value * nodes[b].value; }
    if !a || !b { r += 1000; } else { r += nodes[a].value; }
    if a != null { r += nodes[a].value; }
    if a == null { return -r; }
    guard b else { return r; }
    return r + nodes[a].value - nodes[b].value;
}

fn asserted(m: MaybeNode) -> i64 { assert(m); return nodes[m].value; }

fn pick(c: bool, id: NodeId) -> MaybeNode { return if c { id } else { null }; }

fn same<T>(a: T, b: T) -> bool { return a == b; }

fn replace_first(t: Tree&, id: NodeId) {
    let old = t.root;
    t.root = id;
    if old { t.best = old; }
}

fn main() {
    var list: MaybeNode = null;
    for i in 5 { list = prepend(i as! i32 + 1, list); }
    print(total(list), " ", total(null));
    print(find(list, 3), " ", find(list, 9));
    let first = 0 as NodeId;
    let last = 4 as NodeId;
    print(narrows(first, last), " ", narrows(null, last), " ", narrows(first, null));
    print(asserted(find(list, 4)));
    print(pick(true, first), " ", pick(false, first));

    // Equality: null equals only null.
    let m = find(list, 1);
    let none = find(list, 9);
    print(m == first, " ", m == last, " ", m != null, " ", none == null, " ",
          none == first, " ", m == none, " ", none == none, " ", same(m, none));

    // Conversions: to an index, which aborts on null; as a number once
    // it is one.
    let id = m as NodeId;
    print(id, " ", id + 1);
    if m { let n: i64 = m; print(n * 2); }

    // Defaults and storage.
    var t = Tree { count: 0 };
    print(t);
    replace_first(t, first);
    replace_first(t, last);
    print(t);
    var held: MaybeNode[4] = [null; 4];
    held[2] = last;
    print(held);
    var many: MaybeNode[>..] = [];
    many.resize(3, null);
    many.push(first);
    print(many);
    print(default<MaybeNode>(), " ", default<Tree>(), " ", default<Paint>());
    let ds = default<MaybeNode[3]>();
    print(ds);

    // A fixed array leaves the null its width's highest value.
    let p = Paint { a: 2 as Color };
    print(p, " ", if p.b == null { 0 } else { COLORS[p.b as Color] });

    // Assigning in a narrowed region ends it.
    var w: MaybeNode = first;
    var steps = 0;
    while w {
        steps++;
        w = if w == last { null } else { (w + 1) as NodeId };
    }
    print(steps);
    let x = str(m, ",", none);
    print(x.len, " ", x);

    // Images.
    var tr: Tree[>..] = [];
    tr.push(t); tr.push(Tree { count: 7 });
    var bytes: u8[>..] = [];
    to_bytes(tr, bytes);
    let back, ok = from_bytes<Tree[>..]>(bytes[..]);
    print(ok, " ", back);
    bytes[8] = 200;
    let bad, okb = from_bytes<Tree[>..]>(bytes[..]);
    print(okb, " ", bad.len);
}
