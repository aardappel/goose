// error: .index_of needs a reference rooted at the array itself
// elem is a.nodes[0] at the cycle's entry, but the back edge passes pos's own
// result, an element of b.nodes, so elem is not rooted at a.nodes in the body
// (§3.3, §7.8).
root struct Arena { nodes: i64[>..] }

recursive fn pos(a: Arena&, b: Arena&, elem: i64&, n: i64) -> i64& {
    if n > 0 {
        return pos(a, b, pos(a, b, elem, n - 1), n - 1);
    }
    let _ = a.nodes.index_of(elem);
    return b.nodes[0];
}

fn main() {
    var a = Arena { nodes: [10, 20] };
    var b = Arena { nodes: [30, 40] };
    let _ .= pos(a, b, a.nodes[0], 1);
}
