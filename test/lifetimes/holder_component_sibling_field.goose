// g clears src.b while using a view of src.a out of a holder: another field of
// the owner (§5.1).
root struct Source { a: u8[>..], b: u8[>..] }
struct SliceBox { s: const u8[:] }

fn g(src: Source&, hb: SliceBox) -> i64 {
    let s = hb.s;
    src.b.clear();
    return s.len;
}

fn main() {
    var src = Source { a: [1, 2], b: [3] };
    print(g(src, SliceBox { src.a[..] }), " ", src.b.len);
}
