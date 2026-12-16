// error: cannot assign through this path (const, or a read-only instantiation
// s is writable at the cycle's entry and read-only data at the back edge
// (§7.8, §9.5).
recursive fn f(s: u8[:], k: u8[:], n: i64) {
    if n > 0 { f(k, k, n - 1); return; }
    s[0] = 'X';
}

fn main() {
    var a: u8[>..] = [];
    a.append("hello");
    f(a[..], "lit", 1);
}
