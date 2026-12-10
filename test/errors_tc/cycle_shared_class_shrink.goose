// error: cannot call measure: it shrinks dst.text while s is still used
// first and s share a class at the cycle's entry, and the back edge passes s a
// view of dst.text, which the base case shrinks while s is still used (§5.1,
// §7.8).
root struct Source { text: u8[>..] }
root struct Destination { text: u8[>..] }
struct View { dst: Destination& }

recursive fn measure(dst: Destination&, first: const u8[:], s: const u8[:], n: i64) -> i64 {
    if n > 0 {
        return measure(dst, first, dst.text[..], n - 1);
    } else {
        dst.text.clear();
        return s.len;
    }
}

fn test(v: View&, src: Source&) -> i64 {
    let s = src.text[..];
    return measure(v.dst, s, s, 1);
}

fn main() {
    var src = Source { text: [1] };
    var dst = Destination { text: [2] };
    var v = View { dst: dst };
    print(test(v, src));
}
