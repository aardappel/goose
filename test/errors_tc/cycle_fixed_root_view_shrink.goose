// error: cannot clear dst.text while s is still used
// s views src.text at the cycle's entry and dst.text at the back edge, and the
// activation the back edge enters clears dst.text while s is still used. src
// is passed on unchanged; what changes is the slice parameter's target (§5.1,
// §7.8).
root struct Source { text: u8[1] }
root struct Destination { text: u8[>..] }

recursive fn measure(src: Source&, dst: Destination&, s: const u8[:], n: i64) -> u8 {
    if n > 0 {
        return measure(src, dst, dst.text[..], n - 1);
    } else {
        dst.text.clear();
        return s[0];
    }
}

fn main() {
    var src = Source { text: [1] };
    var dst = Destination { text: [2] };
    print(measure(src, dst, src.text[..], 1));
}
