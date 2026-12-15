// error: cannot clear a while p is still used
// p is null at the cycle's entry, so it points where the back edge points it:
// into a, which the base case clears (§7.8).
recursive fn f(p: i64&?, a: i64[>..]&, n: i64) {
    if n > 0 { f(a[0], a, n - 1); return; }
    a.clear();
    a.push(99);
    if p { print(p); }
}

fn main() {
    var a: i64[>..] = [7];
    f(null, a, 1);
}
