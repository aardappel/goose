// error: cannot clear Source.nodes reached through v while n is still used
// As shrink_through_struct_self_relative, with the clear freeing the Source's
// nodes, which n points into (§3.4, §5.1).
struct Node { v: i64, next: Node&<u32>? }
root struct Source { nodes: Node[>..] }
root struct Destination { nodes: Node[>..] }
struct View { src: Source&, dst: Destination& }

fn transfer(v: View&) -> i64 {
    let n = v.src.nodes[1].next;
    v.src.nodes.clear();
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
