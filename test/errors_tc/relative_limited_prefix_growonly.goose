// xfail: accepts-invalid
// error: past its length
// The same link, received as Node[>..], names whatever the push writes (§§5.3, 4.3).
struct Node { next: Node&<u32>? }

fn limited() -> Node[..] {
    var nodes: Node[..] = [Node {}, Node {}];
    nodes[0].next .= nodes[1];
    nodes.pop_n(1);
    return nodes;
}

fn main() {
    var grown: Node[>..] = limited();
    grown.push(Node {});
    print(grown.len);
}
