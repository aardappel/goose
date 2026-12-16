// error: cannot call clear_get
// error: while s is still used
// pick returns a view of the Source's text or of the Destination's, and
// clear_get frees the Destination's text (§5.1, §9.2).
root struct Source { text: u8[>..] }
root struct Destination { text: u8[>..] }
struct View { src: Source&, dst: Destination& }

fn clear_get(dst: Destination&, s: const u8[:]) -> u8 {
    dst.text.clear();
    return s[0];
}

fn pick(v: View&) -> const u8[:] {
    if v.src.text.len > 1 { return v.src.text[..]; }
    return v.dst.text[..];
}

fn transfer(v: View&) -> u8 {
    return clear_get(v.dst, pick(v));
}

fn main() {
    var source = Source { text: [1] };
    var dest = Destination { text: [2] };
    var v = View { src: source, dst: dest };
    print(transfer(v));
}
