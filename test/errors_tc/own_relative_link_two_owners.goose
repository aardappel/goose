// error: an own value belongs to whatever took it
// Two own fields may not claim one handle: releasing the chain consumes
// each node exactly once, so a node with owners on both sides has no once
// to be (§5.5).
import slot_pool;
struct Node {
    key: i64,
    next: own Node&<u32 in nodes.items>?,
    prev: own Node&<u32 in nodes.items>?,    // also owned: two owners per node
}
var nodes = slot_pool<Node> {};
fn main() {
    let a = nodes.take(Node { key: 1, next: null, prev: null });
    // Node 2 wants both directions of node 1: one handle, two owners.
    let b = nodes.take(Node { key: 2, next: a, prev: a });
}
