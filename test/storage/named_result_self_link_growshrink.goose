// A result built as a grow-shrink array, whose self-relative links are only
// `self` (pointing to the element itself, never to another element), is
// received into a grow-shrink array (§5.2): popping an element removes its
// own link along with it.
struct Ring { v: i64, back: Ring&<u32> }

fn make_rings() -> Ring[>..<] {
    var rs: Ring[>..<] = [];
    rs.push(Ring { v: 10, back: self });
    rs.push(Ring { v: 20, back: self });
    return rs;
}

fn main() {
    var rings: Ring[>..<] = make_rings();
    rings.pop();
    rings.push(Ring { v: 30, back: self });
    print(rings[0].back.v, " ", rings[1].back.v);
}
