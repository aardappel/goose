// g clears a.text while using a view of b.text out of a holder: another owner
// (§5.1).
root struct Source { text: u8[>..] }
struct SliceBox { s: const u8[:] }

fn g(src: Source&, hb: SliceBox) -> i64 {
    let s = hb.s;
    src.text.clear();
    return s.len;
}

fn main() {
    var a = Source { text: [1] };
    var b = Source { text: [2, 3] };
    print(g(a, SliceBox { b.text[..] }), " ", a.text.len);
}
