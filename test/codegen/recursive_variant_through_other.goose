// A variant that holds another by value, whose array holds the first (§3.4).
enum L { A { x: L.B }, B { y: L.A[] } }
fn main() {
    let l: L.. = L.B { y: [L.A { x: L.B { y: [] } }, L.A { x: L.B { y: [L.A { x: L.B { y: [] } }] } }] };
    print(l);
    print(l == l);
}
