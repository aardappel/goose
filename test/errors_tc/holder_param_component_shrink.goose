// error: cannot clear src.text while hb is still used: a reference into it was stored there
// hb holds a view of src.text, which g clears through the owner it is also
// given (§5.1).
root struct Source { text: u8[>..] }
struct SliceBox { s: const u8[:] }

fn g(src: Source&, hb: SliceBox) -> u8 {
    src.text.clear();
    src.text.append("XY");
    return hb.s[0];
}

fn main() {
    var src = Source { text: [1] };
    print(g(src, SliceBox { src.text[..] }));
}
