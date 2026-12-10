// error: cannot call measure: it shrinks dst.text while s is still used
// s views src.text at the cycle's entry and dst.text at the back edge. Source
// holds only fixed-size fields, so no pool rule keeps src's class to the entry
// call's (§5.1, §7.8).
root struct Source { text: u8[1] }
root struct Destination { text: u8[>..] }

recursive fn measure(src: Source&, dst: Destination&, s: const u8[:], n: i64) -> i64 {
    if n > 0 {
        return measure(src, dst, dst.text[..], n - 1);
    } else {
        dst.text.clear();
        return s.len;
    }
}

fn main() {
    var src = Source { text: [1] };
    var dst = Destination { text: [] };
    print(measure(src, dst, src.text[..], 1));
}
