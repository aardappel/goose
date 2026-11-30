// xfail: accepts-invalid
// error: removed element
// The block links it[0] to it[1], and visit then pops it[1] (§§5.1, 7.6).
struct Node { next: Node&<u32>? }

fn visit<F>(xs: Node[>..]&) {
    xs.clear();
    xs.push(Node {});
    xs.push(Node {});
    F(xs);
    xs.pop_n(1);
}

fn main() {
    var xs: Node[>..] = [];
    visit(xs) { it[0].next .= it[1]; };
}
