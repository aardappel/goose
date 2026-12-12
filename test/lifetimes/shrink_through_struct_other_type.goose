// xfail: typecheck cannot call transfer: it may shrink source.text while Source.text reached through v is still used
// clear_len shrinks a Destination's text while s, a view of a Source's text, is still used. A Destination's text is never a Source's, so the call cannot make the two one array (§5.1, #464).
root struct Source { text: u8[>..] }
root struct Destination { text: u8[>..] }
struct View { src: Source&, dst: Destination& }

fn clear_len(dst: Destination&, s: const u8[:]) -> i64 {
    dst.text.clear();
    return s.len;
}

fn transfer(v: View&) -> i64 {
    return clear_len(v.dst, v.src.text[..]);
}

fn main() {
    var source = Source { text: [1] };
    var dest = Destination { text: [2] };
    var v = View { src: source, dst: dest };
    print(transfer(v), " ", dest.text.len);
}
