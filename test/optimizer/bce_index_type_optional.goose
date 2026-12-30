// What an optional index type gives the bounds-check pass (§3.11, §10.5):
// where a test showed a local is not null it is an index of the array, by
// its type, so indexing needs no check wherever the value was loaded from.
// A conversion says nothing of null and keeps its check, also after a region
// that a test opened has ended.

import std;

struct Node { value: i32, next: u32 in? nodes }
var nodes: Node[>..] = [];
type NodeId = u32 in nodes;
type MaybeNode = u32 in? nodes;

checkfree fn total(list: MaybeNode) -> i64 {
    var sum = 0;
    var at = list;
    while at {
        sum += nodes[at].value;                // bce:elide
        at = nodes[at].next;                   // bce:elide
    }
    return sum;
}

// Into another array: one relation between the lengths settles it.
fn parallel(list: MaybeNode, marks: i32[>..]&) -> i64 {
    assert(marks.len >= nodes.len);
    guard list else { return 0; }
    return marks[list];                        // bce:elide
}

fn after(m: MaybeNode) -> i64 {
    var r = 0;
    if m { r += nodes[m].value; }              // bce:elide
    let id = m as NodeId;                      // bce:keep (m may be null here)
    return r + nodes[id].value;                // bce:elide
}

fn either(m: MaybeNode) -> i64 {
    if !m || nodes[m].value == 0 { return 0; } // bce:elide
    return nodes[m].value;                     // bce:elide
}

fn main() {
    var list: MaybeNode = null;
    for i in 4 {
        nodes.push(Node { value: i as! i32 + 1, next: list });
        list = (nodes.len - 1) as NodeId;      // bce:elide
    }
    var marks: i32[>..] = [];
    marks.resize(nodes.len, 7);
    print(total(list), " ", parallel(list, marks), " ", parallel(null, marks));
    print(after(list), " ", either(list), " ", either(null));
}
