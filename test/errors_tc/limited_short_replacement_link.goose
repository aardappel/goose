// xfail: accepts-invalid
// error: past its length
// last names slot 1, which the shorter assignment leaves past the length, and nodes[0] links to it (§§5.3, 4.3).
struct Node { next: Node&<u32>? }

fn shortened() -> Node[..] {
    var nodes: Node[..] = [Node {}, Node {}];
    let last .= nodes[1];
    nodes = [Node {}];
    nodes[0].next .= last;
    return nodes;
}

fn main() { let live: Node[] = shortened(); print(live.len); }
