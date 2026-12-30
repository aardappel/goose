// error: cannot call f: it shrinks g while s is still used
// s is null at the cycle's entry and points into g at the back edge, and b,
// which the base case clears, is g in main's call. That call passes s
// nowhere, which says nothing of where the cycle points it (§5.1, §7.8).
var g: u8[>..] = [7];

recursive fn f(b: u8[>..]&, s: u8&?, n: i64) {
    if n > 0 { f(b, g[0], n - 1); return; }
    b.clear();
    b.push(9);
    if s { print(s); }
}

fn main() {
    f(g, null, 1);
}
