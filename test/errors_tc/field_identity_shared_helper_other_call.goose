// error: cannot clear Destination.text reached through v while b is still used
// As shared_helper in shrink_through_struct_views, using b, which its own
// call's argument puts in the Destination's text, which the clear frees (§5.1,
// §9.2).
root struct Source { text: u8[>..] }
root struct Destination { text: u8[>..] }
struct View { src: Source&, dst: Destination& }

fn tail(s: const u8[:]) -> const u8[:] {
    return s[1..];
}

fn transfer(v: View&) -> u8 {
    let a = tail(v.src.text[..]);
    let b = tail(v.dst.text[..]);
    print(b.len);
    v.dst.text.clear();
    return b[0];
}

fn main() {
    var source = Source { text: [1, 2] };
    var dest = Destination { text: [3, 4] };
    var v = View { src: source, dst: dest };
    print(transfer(v), " ", dest.text.len);
}
