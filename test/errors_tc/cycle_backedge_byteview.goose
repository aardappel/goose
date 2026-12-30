// error: while s is still used
// s views bytes at the cycle's entry and the memory of a's i64s at the back
// edge, which the base case clears (§5.1, §7.8).
recursive fn f(s: const u8[:], a: i64[>..]&, n: i64) {
    if n > 0 { f(bytes_of(a[..]), a, n - 1); return; }
    a.clear();
    a.push(99);
    print(s[0]);
}

fn main() {
    var a: i64[>..] = [7];
    var t: u8[>..]  = [1];
    f(t[..], a, 1);
}
