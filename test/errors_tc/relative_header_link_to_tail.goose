// xfail: accepts-invalid
// error: removed element
// The helper links list.first to list.nodes[0], which the clear removes (§5.1).
struct Node { flag: bool }
struct List { value: i64, saved: i64&<u32>?, first: Node&<u32>?, nodes: Node[>..] }

fn link(list: List&) {
    list.first .= list.nodes[0];
    list.saved .= list.value;
}

fn main() {
    var list = List { value: 42, nodes: [Node { flag: true }] };
    link(list);
    list.nodes.clear();
}
