// error: cannot clear dst.text while s is still used
// transfer passes start a view of the Source's text, and start passes it to
// measure as both first and s. measure's recursive call passes s a view of
// dst.text instead, which the clear then frees while s is still used. Telling
// the Source's text from the Destination's must not let this through (§5.1,
// §7.8, §9.2).
root struct Source { text: u8[>..] }
root struct Destination { text: u8[>..] }
struct View { src: Source&, dst: Destination& }

recursive fn measure(dst: Destination&, first: const u8[:], s: const u8[:], n: i64) -> i64 {
    if n > 0 {
        return measure(dst, first, dst.text[..], n - 1);
    } else {
        dst.text.clear();
        return s.len;
    }
}

fn start(dst: Destination&, s: const u8[:]) -> i64 {
    return measure(dst, s, s, 1);
}

fn transfer(v: View&) -> i64 {
    return start(v.dst, v.src.text[..]);
}

fn main() {
    var src = Source { text: [1] };
    var dst = Destination { text: [2] };
    var v = View { src: src, dst: dst };
    print(transfer(v));
}
