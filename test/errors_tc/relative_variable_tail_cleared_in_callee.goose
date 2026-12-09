// error: cannot call wipe, which shrinks list: list may hold a self-relative link beside the array to a removed element
// wipe clears list.nodes, whose elements vary in size, while list.head links to one (§5.1).
struct Node { name: u8[], next: Node&<u32>? }
struct List { head: Node&<u32>?, nodes: Node[>..] }

fn wipe(l: List&) { l.nodes.clear(); }

fn main() {
    var list = List { nodes: [] };
    list.head .= list.nodes.push(Node { name: "bb" });
    wipe(list);
}
