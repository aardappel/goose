// Received as Node[..], the result keeps its capacity, so the link still reads the popped slot (§5.3).
struct Node { v: i64, next: Node&<u32>? }

fn limited() -> Node[..] {
    var nodes: Node[..] = [Node { v: 1 }, Node { v: 2 }];
    nodes[0].next .= nodes[1];
    nodes.pop_n(1);
    return nodes;
}

fn main() {
    let prefix: Node[..] = limited();
    let next .= prefix[0].next;
    if next { print(prefix.len, " ", next.v); }
}
