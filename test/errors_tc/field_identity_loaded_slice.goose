// error: cannot call transfer
// error: dest.text while s is still used
// s is loaded out of b, which holds a view of dest.text. A slice read out of
// storage gets no field from where it was read, so nothing tells s apart from
// what the clear frees (§5.1, §9.2).
root struct Source { text: u8[>..] }
root struct Destination { text: u8[>..] }
struct View { src: Source&, dst: Destination& }
struct Box { r: const u8[:] }

fn transfer(v: View&, b: Box&) -> u8 {
    let s = b.r;
    v.dst.text.clear();
    return s[0];
}

fn main() {
    var source = Source { text: [1] };
    var dest = Destination { text: [2] };
    var v = View { src: source, dst: dest };
    var b = Box { r: dest.text[..] };
    print(transfer(v, b));
}
