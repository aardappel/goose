// error: cannot receive a value holding self-relative references into Node[>..<]
// Receiving a linked result into a grow-shrink struct field or through a branch
// is rejected the same way as a direct declaration (§5.2).
struct Node { v: i64, next: Node&<u32>? }
struct Holder { nodes: Node[>..<] }

fn linked() -> Node[] {
    var nodes: Node[] = [Node { v: 1 }, Node { v: 2 }];
    nodes[0].next .= nodes[1];
    return nodes;
}

fn main() {
    var h = Holder { nodes: if true { linked() } else { [] } };
    print(h.nodes.len);
}
