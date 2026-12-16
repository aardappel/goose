// error: while r is still used: it may hold a reference or slice into it
// r is bound to a view of the Source's text and then of the Destination's,
// and the clear frees the Destination's text (§5.1, §9.2).
root struct Source { text: u8[>..] }
root struct Destination { text: u8[>..] }
struct View { src: Source&, dst: Destination& }

fn transfer(v: View&) -> u8 {
    var r: const u8[:] = v.src.text[..];
    if v.dst.text.len > 0 { r = v.dst.text[..]; }
    v.dst.text.clear();
    return r[0];
}

fn main() {
    var source = Source { text: [1] };
    var dest = Destination { text: [2] };
    var v = View { src: source, dst: dest };
    print(transfer(v));
}
