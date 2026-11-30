// xfail: accepts-invalid
// error: removed element
// The literal assigned to nodes[0] links it to nodes[1], which the pop removes (§5.1).
struct Node { next: Node&<u32>? }
fn main() {
    var nodes: Node[>..] = [Node {}; 2];
    nodes[0] = Node { next: nodes[1] };
    nodes.pop();
}
