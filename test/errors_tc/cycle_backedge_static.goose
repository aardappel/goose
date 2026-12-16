// error: while s is still used
// s is static data at the cycle's entry and a view of a at the back edge,
// which the base case clears: such a back edge is checked as a call of its
// own (§7.8).
recursive fn f(s: const u8[:], a: u8[>..]&, n: i64) {
    if n > 0 { f(a[..], a, n - 1); return; }
    a.clear();
    a.append("XY");
    print(s);
}

fn main() {
    var a: u8[>..] = [];
    a.append("hello");
    f("lit", a, 1);
}
