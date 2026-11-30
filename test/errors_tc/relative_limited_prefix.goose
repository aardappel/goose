// xfail: accepts-invalid
// error: past its length
// nodes[0] keeps a link to the popped slot, which a Node[] does not keep (§§5.3, 4.3).
struct Node { next: Node&<u32>? }

fn limited() -> Node[..] {
    var nodes: Node[..] = [Node {}, Node {}];
    nodes[0].next .= nodes[1];
    nodes.pop_n(1);
    return nodes;
}

fn main() {
    let prefix: Node[] = limited();
    print(prefix.len);
}
