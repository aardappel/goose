// error: cannot call f, which shrinks dst.text while s is still used
// The back edge passes the result of a back edge, a view of dst.text, for s,
// which the entry call rooted at a's text, and the base case clears dst.text
// while s is still used (§5.1, §7.8).
root struct Source { text: u8[>..] }
root struct Destination { text: u8[>..] }

recursive fn f(a: Source&, dst: Destination&, s: const u8[:], n: i64) -> const u8[:] {
    if n > 0 {
        return f(a, dst, f(a, dst, s, n - 1), n - 1);
    }
    dst.text.clear();
    let _ = s[0];
    dst.text.push(99);
    return dst.text[..];
}

fn main() {
    var src = Source { text: [1] };
    var dst = Destination { text: [2] };
    let _ = f(src, dst, src.text[..], 1);
}
