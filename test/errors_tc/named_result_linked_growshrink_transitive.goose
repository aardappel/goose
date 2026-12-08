// error: cannot receive a value holding self-relative references into Node[>..<]
// Self-relative links stored through a helper function and forwarded through a
// wrapper still prevent receiving the result into a grow-shrink array (§5.2).
struct Node { v: i64, next: Node&<u32>? }

fn wire(ns: Node[:]) { ns[0].next .= ns[1]; }

fn linked_via_wire() -> Node[>..] {
    var nodes: Node[>..] = [Node { v: 1 }, Node { v: 2 }];
    wire(nodes);
    return nodes;
}

fn wrap() -> Node[>..] { return linked_via_wire(); }

fn main() {
    var nodes: Node[>..<] = [];
    nodes = wrap();
    print(nodes.len);
}
