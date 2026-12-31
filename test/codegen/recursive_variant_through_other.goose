// A variant that holds another by value, whose array holds the first (§3.4).
enum L { A { x: L.B }, B { y: L.A[] } }
enum Tree { Node { n: f64, sub: Tree.Node[varint] } }
enum Expr { Lit { id: u8 }, Sum { terms: Expr..[] } }
fn main() {
    let l: L.. = L.B { y: [L.A { x: L.B { y: [] } }, L.A { x: L.B { y: [L.A { x: L.B { y: [] } }] } }] };
    print(l);
    print(l == l);
    let xs: L..[>..] = [copy(l)];
    let back, ok = from_bytes<L..[>..]>(xs.to_bytes());
    print(ok, " ", back == xs);

    // A node is a float and an array with a one-byte count and four-byte size.
    let ns: Tree.Node[>..] = [Tree.Node { n: 3, sub: [Tree.Node { n: 1, sub: [] }] }];
    let image = ns.to_bytes();
    let nodes, valid = from_bytes<Tree.Node[>..]>(image);
    print(image.len, " ", valid, " ", nodes == ns);

    // The enum is recursive, but its leaf array needs only the count.
    let groups: Expr.Lit[][>..] = [[Expr.Lit { id: 1 }]];
    print(groups.to_bytes().len);
}
