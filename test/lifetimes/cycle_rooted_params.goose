// A recursive fn whose back edges pass a parameter on unchanged keeps what
// the entry call established about it: that it is an element of a field,
// or that it views storage the clear does not free (§3.3, §3.9, §5.1, §7.8).
// Each function is a case of its own, which main runs in order.
root struct Arena { nodes: i64[>..] }

// index_of: elem is an element of a.nodes on every call, since the recursive
// call passes it on unchanged, so a.nodes.index_of(elem) is allowed (§3.3,
// §7.8).
recursive fn index_of_pos(a: Arena&, elem: i64&, n: i64) -> i64 {
    if n == 0 { return a.nodes.index_of(elem); }
    return index_of_pos(a, elem, n - 1);
}

fn index_of() {
    var a = Arena { nodes: [10, 20] };
    print(index_of_pos(a, a.nodes[1], 2));
}

// index_of_holder: As index_of, with a by-value holder of a also passed on
// unchanged (§3.3, §7.8).
struct Box { a: Arena& }

recursive fn index_of_holder_pos(a: Arena&, b: Box, elem: i64&, n: i64) -> i64 {
    if n == 0 { return a.nodes.index_of(elem); }
    return index_of_holder_pos(a, b, elem, n - 1);
}

fn index_of_holder() {
    var a = Arena { nodes: [10, 20] };
    print(index_of_holder_pos(a, Box { a }, a.nodes[1], 1));
}

// relative_link: e is an element of a.nodes on every call, since the
// recursive call passes it on unchanged, so the self-relative link setlink
// stores stays within a (§3.9, §7.8).
struct Node { next: Node&<u32>? }
root struct NodeArena { nodes: Node[>..] }

fn relative_link_setlink(a: NodeArena&, e: Node&) { a.nodes[0].next .= e; }

recursive fn relative_link_link(a: NodeArena&, e: Node&, n: i64) {
    if n > 0 { relative_link_link(a, e, n - 1); return; }
    relative_link_setlink(a, e);
}

fn relative_link() {
    var a = NodeArena { nodes: [Node { null }, Node { null }] };
    relative_link_link(a, a.nodes[1], 1);
    print(a.nodes[0].next != null);
}

// shared_class_view: first and other both view source at the entry call. The
// recursive call passes other a view of d.text but first unchanged, so the clear
// frees nothing first views (§5.1, §7.8).
root struct D { text: u8[>..] }

recursive fn shared_class_view_f(d: D&, first: const u8[:], other: const u8[:], n: i64) -> i64 {
    if n > 0 { return shared_class_view_f(d, first, d.text[..], n - 1); }
    d.text.clear();
    return first.len;
}

fn shared_class_view() {
    var d = D { text: [1] };
    var source: u8[>..] = [2];
    print(shared_class_view_f(d, source[..], source[..], 1));
}

fn main() {
    index_of();
    index_of_holder();
    relative_link();
    shared_class_view();
}
