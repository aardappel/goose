// error: while s is still used: it may hold a reference or slice into it
// hb's view points into src.text, which g clears before using it. Its contents
// were recorded at hb's class before the class became src's text field, so no
// parameter stood for them at the call (§5.1).
root struct Source { text: u8[>..] }
struct SliceBox { s: const u8[:] }

fn g(src: Source&, hb: SliceBox) -> i64 {
    let s = hb.s;
    src.text.clear();
    return s.len;
}

fn main() {
    var src = Source { text: [1] };
    print(g(src, SliceBox { src.text[..] }));
}
