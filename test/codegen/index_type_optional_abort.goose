// Null is above every length, so converting a null into an index aborts as
// any index past the end does (§3.11), and a conversion that a test's region
// precedes keeps its check.

import std;

var nodes: i32[>..] = [];
type NodeId = u32 in nodes;
type MaybeNode = u32 in? nodes;

fn value(m: MaybeNode) -> i64 {
    var r = 0;
    if m { r += nodes[m]; }
    return r + nodes[m as NodeId];
}

fn main() {
    for v in 3 { nodes.push(v as i32); }
    print(value(2 as NodeId));
    print(value(null));
    print("not reached");
}
