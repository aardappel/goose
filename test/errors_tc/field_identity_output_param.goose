// error: cannot clear out (which v.dst.text may point at) while s is still used
// out may refer to the Destination's text, which the clear frees: s views
// what out refers to, not another field (§5.1, §9.2).
root struct Source { text: u8[>..] }
root struct Destination { text: u8[>..] }
struct View { src: Source&, dst: Destination& }

fn transfer(v: View&, out: u8[>..]&) -> u8 {
    let s = out[..];
    v.dst.text.clear();
    return s[0];
}

fn main() {
    var source = Source { text: [1] };
    var dest = Destination { text: [2] };
    var v = View { src: source, dst: dest };
    print(transfer(v, dest.text));
}
