// xfail: accepts-invalid
// error: removed element
// list.head links into list.nodes, which the clear empties. The next push reuses those bytes (§5.1).
struct Node { name: u8[], next: Node&<u32>? }
struct List { head: Node&<u32>?, nodes: Node[>..] }

fn main() {
    var list = List { nodes: [] };
    list.nodes.push(Node { name: "a" });
    list.head .= list.nodes.push(Node { name: "bb" });
    list.nodes.clear();
    list.nodes.push(Node { name: "xxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxx" });
    let head .= list.head;
    if head { print(head.name.len); }
}
