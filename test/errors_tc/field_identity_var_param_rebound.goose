// error: cannot clear Destination.text reached through v while s is still used
// s is a var parameter given a view of the Source's text, which the body may
// rebind to a view of the Destination's, and the clear frees the
// Destination's text (§5.1, §9.2).
root struct Source { text: u8[>..] }
root struct Destination { text: u8[>..] }
struct View { src: Source&, dst: Destination& }

fn clear_get(v: View&, var s: const u8[:]) -> u8 {
    if v.dst.text.len > 0 { s = v.dst.text[..]; }
    v.dst.text.clear();
    return s[0];
}

fn transfer(v: View&) -> u8 {
    return clear_get(v, v.src.text[..]);
}

fn main() {
    var source = Source { text: [1] };
    var dest = Destination { text: [2] };
    var v = View { src: source, dst: dest };
    print(transfer(v), " ", dest.text.len);
}
