// error: while s is still used: it may hold a reference or slice into it
// As holder_component_owner, with a slice parameter in the holder's class
// (§5.1).
root struct Source { text: u8[>..] }
struct SliceBox { s: const u8[:] }

fn g(src: Source&, t: const u8[:], hb: SliceBox) -> i64 {
    let n = t.len;
    let s = hb.s;
    src.text.clear();
    return n + s.len;
}

fn main() {
    var src = Source { text: [1] };
    print(g(src, src.text[..], SliceBox { src.text[..] }));
}
