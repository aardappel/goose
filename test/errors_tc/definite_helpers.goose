// error: this division can only fail: `none()` is always 0 at this point
// error: this remainder can only fail: `none()` is always 0 at this point
// error: this index can only fail: `none() - 1 >= 0` is never so at this point
// error: this index can only fail: `1 < a.len` is never so at this point
// error: this division can only fail: `identity(0)` is always 0 at this point
// A reachable function is checked for arbitrary arguments. An unrelated
// contract in its text has no bearing on a helper's value (§9.3).
fn none() -> i64 { 0 }
fn identity(n: i64) -> i64 { n }
fn one() -> r: i64 ensures r == 1 { 1 }
fn divide(n: i64) -> i64 {
    if n > 5 { return 4 / none(); }
    5
}
fn remainder(n: i64) -> i64 {
    if n > 5 { return 4 % none(); }
    if false { let unused = one(); }
    5
}
fn before(xs: i64[:], n: i64) -> i64 {
    if n > 5 { return xs[none() - 1]; }
    5
}
fn joined(n: i64) -> i64 {
    var a: i64[>..] = [];
    if n == 1 { a.push(4); } else { a.push(5); }
    a[1]
}
let initial = 4 / identity(0);
fn main() {
    let xs = [1, 2];
    print(divide(1), remainder(1), before(xs[..], 1), joined(1), initial);
}
