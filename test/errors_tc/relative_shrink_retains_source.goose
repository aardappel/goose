// xfail: accepts-invalid
// error: removed element
// nodes[2] survives the resize with a link to the removed nodes[3] (§5.1).
struct Node { next: Node&<u32>? }
fn main() {
    var nodes: Node[>..] = [Node {}; 4];
    nodes[2].next .= nodes[3];
    nodes.resize(3);
}
