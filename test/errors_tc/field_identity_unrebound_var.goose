// error: cannot clear Destination.text reached through v while r is still used
// r is a var, never rebound here, bound to a view of the Source's text. A
// same-depth rebind could retarget it into the Destination's text, so the
// clear is checked against r all the same (§5.1, §9.2).
root struct Source { text: u8[>..] }
root struct Destination { text: u8[>..] }
struct View { src: Source&, dst: Destination& }

fn transfer(v: View&) -> u8 {
    var r: const u8[:] = v.src.text[..];
    v.dst.text.clear();
    return r[0];
}

fn main() {
    var source = Source { text: [1] };
    var dest = Destination { text: [2] };
    var v = View { src: source, dst: dest };
    print(transfer(v), " ", dest.text.len);
}
