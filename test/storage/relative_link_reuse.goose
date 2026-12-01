// A link to an element a shrink removes reads a value of the element type:
// the removed one until the array grows over its slot, then the new one
// (type-safe reuse, §§5.1, 9.4), whether from another element, the value
// the array is the tail of, or an `in` pool link.
struct Node { v: i64, next: Node&<u32>? }
struct List { head: Node&<u32>?, nodes: Node[>..] }
var pool: Node[>..] = [];
struct Ref { node: Node&<u32 in pool>? }

fn show(link: Node&?) {
    if link { print(link.v); } else { print("null"); }
}

fn main() {
    var nodes: Node[>..] = [Node { v: 1 }, Node { v: 2 }];
    nodes[0].next .= nodes[1];
    nodes.pop();
    show(nodes[0].next);
    nodes.push(Node { v: 3 });
    show(nodes[0].next);

    var list = List { nodes: [Node { v: 4 }] };
    list.head .= list.nodes[0];
    list.nodes.clear();
    list.nodes.push(Node { v: 5 });
    show(list.head);

    var r = Ref { node: pool.push(Node { v: 6 }) };
    pool.clear();
    pool.push(Node { v: 7 });
    show(r.node);
}
