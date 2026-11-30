// error: as Node[..1] keeps only its live elements
// p keeps one slot, so nodes[0]'s link to slot 2 would name what lies past it (§§5.3, 4.3).
struct Node { v: i64, next: Node&<u32>? }

fn limited() -> Node[..] {
    var nodes: Node[..] = [Node { v: 1 }, Node { v: 2 }, Node { v: 3 }];
    nodes[0].next .= nodes[2];
    nodes.pop_n(2);
    return nodes;
}

fn main() {
    let p: Node[..1] = limited();
    print(p.len);
}
