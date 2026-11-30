// xfail: accepts-invalid
// error: past its length
// view keeps its length across the pop_n, so view[..][1] is slot 2, past the length (§§5.3, 4.3).
struct Node { next: Node&<u32>? }

fn saved_slice() -> Node[..] {
    var nodes: Node[..] = [Node {}; 3];
    let view = nodes[1..];
    nodes.pop_n(1);
    nodes[0].next .= view[..][1];
    return nodes;
}

fn main() { let live: Node[] = saved_slice(); print(live.len); }
