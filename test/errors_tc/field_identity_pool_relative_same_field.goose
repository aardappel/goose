// error: cannot clear pools.items while n is still used
// As shrink_through_struct_pool_relative, with the clear freeing pools.items,
// which n points into (§3.9, §5.1).
struct Node { v: i64 }
root struct Pools { items: Node[>..] = [] }
var pools = Pools {};
struct Link { to: Node&<u32 in pools.items> }
root struct Destination { nodes: Node[>..] }
struct View { link: Link&, dst: Destination& }

fn transfer(v: View&) -> i64 {
    let n: Node& = v.link.to;
    pools.items.clear();
    return n.v;
}

fn main() {
    pools.items.push(Node { v: 7 });
    var l = Link { to: pools.items[0] };
    var dest = Destination { nodes: [Node { v: 2 }] };
    var v = View { link: l, dst: dest };
    print(transfer(v), " ", dest.nodes.len);
}
