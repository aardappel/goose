// xfail: typecheck copying a value of type Node[>..], which contains self-relative references
// A one-name binding takes the first result, and from_bytes's verdict may be dropped (§7.1, design/serialization.md).
struct Node { v: i64, next: Node&<u32>? }

fn main() {
    var source: Node[>..] = [Node { v: 1 }, Node { v: 2 }];
    source[0].next .= source[1];
    let nodes = from_bytes<Node[>..]>(source.to_bytes());
    let next .= nodes[0].next;
    if next { print(next.v); }
}
