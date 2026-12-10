// error: while s is still used: it may hold a reference or slice into it
// As holder_component_owner, with the holder before the owner it holds a view
// into (§5.1).
root struct Source { text: u8[>..] }
struct SliceBox { s: const u8[:] }

fn g(hb: SliceBox, src: Source&) -> i64 {
    let s = hb.s;
    src.text.clear();
    return s.len;
}

fn main() {
    var src = Source { text: [1] };
    print(g(SliceBox { src.text[..] }, src));
}
