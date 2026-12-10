// error: cannot call measure: it may shrink r.b while s is still used
// s views r.a at the cycle's entry and r.b at the back edge. The by-value
// Holder shares r's class, so no pool rule keeps the back edge's arguments to
// the entry call's, and the shrink of r.b frees what s views (§5.1, §7.8).
root struct S { a: u8[>..], b: u8[>..] }
struct Holder { owner: S& }

recursive fn measure(r: S&, h: Holder, s: const u8[:], n: i64) -> i64 {
    if n > 0 {
        return measure(r, h, r.b[..], n - 1);
    }
    r.b.clear();
    return s[0];
}

fn main() {
    var r = S { a: [1], b: [2] };
    print(measure(r, Holder { owner: r }, r.a[..], 1));
}
