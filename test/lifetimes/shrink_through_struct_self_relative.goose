// n is a self-relative link loaded from a Source's node, so it points into the
// Source's nodes, and the clear frees the Destination's (§3.4, §3.9, §5.1,
// #464).
struct Node { v: i64, next: Node&<u32>? }
root struct Source { nodes: Node[>..] }
root struct Destination { nodes: Node[>..] }
struct View { src: Source&, dst: Destination& }

fn transfer(v: View&) -> i64 {
    let n = v.src.nodes[1].next;
    v.dst.nodes.clear();
    if n { return n.v; }
    return 0;
}

fn main() {
    var source = Source { nodes: [Node { v: 7 }, Node { v: 1 }] };
    source.nodes[1].next .= source.nodes[0];
    var dest = Destination { nodes: [Node { v: 2 }] };
    var v = View { src: source, dst: dest };
    print(transfer(v), " ", dest.nodes.len);
}
