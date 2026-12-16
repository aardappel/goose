// xfail: typecheck cannot clear Destination.text reached through v while s is still used: it may hold a reference or slice into it
// A defer clears the Destination's text at the end of a block while s, a view
// of the Source's text, is used after it (§5.1, §6.6, #464).
root struct Source { text: u8[>..] }
root struct Destination { text: u8[>..] }
struct View { src: Source&, dst: Destination& }

fn transfer(v: View&) -> u8 {
    let s = v.src.text[..];
    {
        defer v.dst.text.clear();
        print(s[0]);
    }
    return s[0];
}

fn main() {
    var source = Source { text: [1] };
    var dest = Destination { text: [2] };
    var v = View { src: source, dst: dest };
    print(transfer(v), " ", dest.text.len);
}
