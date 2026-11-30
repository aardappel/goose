// xfail: accepts-invalid
// error: past its length
// trim_at_exit's defer pops the slot that nodes[0] links to (§§5.3, 6.6).
struct Node { next: Node&<u32>? }
fn trim_at_exit(nodes: Node[..]&) { defer { nodes.pop_n(1); } }
fn pair() -> Node[..] {
    var nodes: Node[..] = [Node {}, Node {}];
    nodes[0].next .= nodes[1];
    trim_at_exit(nodes);
    return nodes;
}
fn main() { let prefix: Node[] = pair(); print(prefix.len); }
