// error: cannot receive a value holding self-relative references into Node[>..<]
// A named result into which the callee stored self-relative links cannot be
// received into a grow-shrink array: a subsequent pop would free the target
// element while the stored link still names it (§5.2).
struct Node { v: i64, next: Node&<u32>? }

fn linked() -> Node[] {
    var nodes: Node[] = [Node { v: 1 }, Node { v: 2 }];
    nodes[0].next .= nodes[1];
    return nodes;
}

fn main() {
    var nodes: Node[>..<] = linked();
    print(nodes.len);
}
