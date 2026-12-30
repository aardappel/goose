// error: while s is still used
// t and s view one array at the cycle's entry, and the back edge passes s a
// view of d, which the base case clears (§5.1, §7.8).
recursive fn f(d: u8[>..]&, t: const u8[:], s: const u8[:], n: i64) {
    if n > 0 { f(d, t, d[..], n - 1); return; }
    d.clear();
    d.push(9);
    print(s[0], " ", t[0]);
}

fn main() {
    var a: u8[>..] = [1];
    var d: u8[>..] = [2];
    f(d, a[..], a[..], 1);
}
