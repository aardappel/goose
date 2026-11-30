// xfail: accepts-invalid
// error: removed element
// The decoded image keeps the link from element 0 to element 1, which trim's resize removes (§§5.1, 9.4).
struct Node { v: i64, next: Node&<u32>? }
fn trim(nodes: Node[>..]&) {
    if nodes.len > 1 { nodes.resize(1); }
}
fn main() {
    var source: Node[>..] = [Node { v: 1 }, Node { v: 2 }];
    source[0].next .= source[1];
    var nodes, ok = from_bytes<Node[>..]>(source.to_bytes());
    trim(nodes);
    let next .= nodes[0].next;
    print(ok, " ", nodes.len, " ", next != null);
}
