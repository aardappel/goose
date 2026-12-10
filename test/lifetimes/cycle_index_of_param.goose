// xfail: typecheck .index_of needs a reference rooted at the array itself
// elem is an element of a.nodes on every call, since the back edge passes it on
// unchanged, but a recursive fn no longer roots a parameter at another
// parameter's field as the entry call passed it (cycle_index_of_result), so
// index_of refuses it (§3.3, §7.8).
root struct Arena { nodes: i64[>..] }

recursive fn pos(a: Arena&, elem: i64&, n: i64) -> i64 {
    if n == 0 { return a.nodes.index_of(elem); }
    return pos(a, elem, n - 1);
}

fn main() {
    var a = Arena { nodes: [10, 20] };
    print(pos(a, a.nodes[1], 2));
}
