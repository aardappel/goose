// xfail: accepts-invalid
// error: past its length
// make's result, built in nodes[0], links to slot 2, which the pop_n left past the length (§§5.3, 7.3).
struct Node { next: Node&<u32>? }

fn make(first: Node&, second: Node&) -> Node { Node { next: second } }

fn pair() -> Node[..] {
    var nodes: Node[..] = [Node {}; 3];
    let stale .= nodes[2];
    nodes.pop_n(1);
    nodes[0] = make(nodes[1], stale);
    return nodes;
}

fn main() { let live: Node[] = pair(); print(live.len); }
