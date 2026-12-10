// error: cannot clear src.text while hb is still used: a reference into it was stored there
// As holder_component_owner, using the holder itself after the clear (§5.1).
root struct Source { text: u8[>..] }
struct SliceBox { s: const u8[:] }

fn g(src: Source&, hb: SliceBox) -> i64 {
    src.text.clear();
    return hb.s.len;
}

fn main() {
    var src = Source { text: [1] };
    print(g(src, SliceBox { src.text[..] }));
}
