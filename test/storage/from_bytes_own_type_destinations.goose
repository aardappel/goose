// from_bytes builds its array in a destination of its own type, so its links stay valid there
// without the verdict: an annotated binding, an assignment, and a branch's value (§7.1, design/serialization.md).
struct Node { v: i64, next: Node&<u32>? }

fn show(nodes: Node[>..]&) {
    let next .= nodes[0].next;
    if next { print(next.v); }
}

fn main() {
    var source: Node[>..] = [Node { v: 1 }, Node { v: 2 }];
    source[0].next .= source[1];
    let annotated: Node[>..] = from_bytes<Node[>..]>(source.to_bytes());
    show(annotated);
    var assigned: Node[>..] = [];
    assigned = from_bytes<Node[>..]>(source.to_bytes());
    show(assigned);
    let pick = source.len > 1;
    let empty: u8[1] = [0];
    let branch = if pick { from_bytes<Node[>..]>(source.to_bytes()) }
                 else { from_bytes<Node[>..]>(empty) };
    show(branch);
}
