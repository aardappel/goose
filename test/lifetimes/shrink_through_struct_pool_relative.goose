// n is a reference loaded through an `in pools.items` link, so it points into
// pools.items, and the clear frees the Destination's nodes (§3.9, §5.1, §9.2,
// #464).
struct Node { v: i64 }
root struct Pools { items: Node[>..] = [] }
var pools = Pools {};
struct Link { to: Node&<u32 in pools.items> }
root struct Destination { nodes: Node[>..] }
struct View { link: Link&, dst: Destination& }

fn transfer(v: View&) -> i64 {
    let n: Node& = v.link.to;
    v.dst.nodes.clear();
    return n.v;
}

fn main() {
    pools.items.push(Node { v: 7 });
    var l = Link { to: pools.items[0] };
    var dest = Destination { nodes: [Node { v: 2 }] };
    var v = View { link: l, dst: dest };
    print(transfer(v), " ", dest.nodes.len);
}
