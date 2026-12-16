// error: while r is still used: it may hold a reference or slice into it
// r is a view of the Source's text or of the Destination's, and the clear
// frees the Destination's text (§5.1, §9.2).
root struct Source { text: u8[>..] }
root struct Destination { text: u8[>..] }
struct View { src: Source&, dst: Destination& }

fn transfer(v: View&) -> u8 {
    let r = if v.src.text.len > 1 { v.src.text[..] } else { v.dst.text[..] };
    v.dst.text.clear();
    return r[0];
}

fn main() {
    var source = Source { text: [1] };
    var dest = Destination { text: [2] };
    var v = View { src: source, dst: dest };
    print(transfer(v));
}
