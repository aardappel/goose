// g uses the holder's view of src.text only before it clears src.text (§5.1).
root struct Source { text: u8[>..] }
struct SliceBox { s: const u8[:] }

fn g(src: Source&, hb: SliceBox) -> i64 {
    let n = hb.s.len;
    src.text.clear();
    return n;
}

fn main() {
    var src = Source { text: [1, 2] };
    print(g(src, SliceBox { src.text[..] }), " ", src.text.len);
}
