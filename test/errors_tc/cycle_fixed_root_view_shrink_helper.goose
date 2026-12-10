// error: cannot call measure: it shrinks dst.text while s is still used
// As cycle_fixed_root_view_shrink, with a function outside the cycle doing the
// shrink.
root struct Source { text: u8[1] }
root struct Destination { text: u8[>..] }

fn g(src: Source&, dst: Destination&, s: const u8[:]) -> i64 {
    dst.text.clear();
    return s.len;
}

recursive fn measure(src: Source&, dst: Destination&, s: const u8[:], n: i64) -> i64 {
    if n > 0 {
        return measure(src, dst, dst.text[..], n - 1);
    }
    return g(src, dst, s);
}

fn main() {
    var src = Source { text: [1] };
    var dst = Destination { text: [] };
    print(measure(src, dst, src.text[..], 1));
}
