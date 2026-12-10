// error: while s is still used: it may hold a reference or slice into it
// As holder_component_owner, with src and dst one class: g clears dst.text,
// which is src.text (§5.1).
root struct Source { text: u8[>..] }
struct SliceBox { s: const u8[:] }

fn g(src: Source&, dst: Source&, hb: SliceBox) -> i64 {
    let s = hb.s;
    dst.text.clear();
    return s.len;
}

fn main() {
    var src = Source { text: [1] };
    print(g(src, src, SliceBox { src.text[..] }));
}
