// xfail: typecheck a relative reference must point within the same root as its location
// e is an element of a.nodes on every call, since the back edge passes it on
// unchanged, so the self-relative link setlink stores stays within a. A
// recursive fn no longer roots a parameter at another parameter's field as the
// entry call passed it (cycle_index_of_result), so the link is refused (§3.9,
// §7.8).
struct Node { next: Node&<u32>? }
root struct Arena { nodes: Node[>..] }

fn setlink(a: Arena&, e: Node&) { a.nodes[0].next .= e; }

recursive fn link(a: Arena&, e: Node&, n: i64) {
    if n > 0 { link(a, e, n - 1); return; }
    setlink(a, e);
}

fn main() {
    var a = Arena { nodes: [Node { null }, Node { null }] };
    link(a, a.nodes[1], 1);
    print(a.nodes[0].next != null);
}
