// xfail: typecheck .index_of needs a reference rooted at the array itself
// As cycle_index_of_param, with a by-value holder of a also passed on unchanged
// (§3.3, §7.8).
root struct Arena { nodes: i64[>..] }
struct Box { a: Arena& }

recursive fn pos(a: Arena&, b: Box, elem: i64&, n: i64) -> i64 {
    if n == 0 { return a.nodes.index_of(elem); }
    return pos(a, b, elem, n - 1);
}

fn main() {
    var a = Arena { nodes: [10, 20] };
    print(pos(a, Box { a }, a.nodes[1], 1));
}
