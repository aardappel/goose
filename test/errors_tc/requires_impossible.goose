// error: this call can only fail: at requires `i < xs.len` (here `xs.len < xs.len`), which is never so at this point
// error: this call can only fail: at requires `i >= 0` (here `-1 >= 0`), which is never so at this point
// error: this call can only fail: at requires `i < xs.len`, which is never so at this point
// error: this call can only fail: at requires `i < xs.len` (here `3 < table.len`), which is never so at this point
// error: this call can only fail: area requires `k > 0` (here `0 > 0`), which is never so at this point
// error: this call can only fail: even requires `n % 2 == 0` (here `7 % 2 == 0`), which is never so at this point
// error: this call can only fail: at requires `i < xs.len` (here `N < xs.len`), which is never so at this point
// A call whose own function shows that it breaks the clause (§7.17) is a
// mistake wherever it runs, in a body every call of was inlined as well.
let table: i64[3] = [1, 2, 3];
fn at(xs: i64[:], i: i64) -> i64 requires i >= 0 && i < xs.len { xs[i] }
fn last(xs: i64[:]) -> i64 { at(xs, xs.len) }
fn before(xs: i64[:]) -> i64 { at(xs, -1) }
fn past(xs: i64[:], n: i64) -> i64 {
    if n < xs.len { return 0; }
    let i = n;
    at(xs, i)
}
enum Shape { Sq { n: i64 }, Bar { w: i64, h: i64 } }
fn area(s: Shape.Sq, k: i64) -> i64 requires k > 0 { s.n * s.n * k }
fn area(s: Shape.Bar, k: i64) -> i64 requires k > 0 && k < 100 { s.w * s.h * k }
fn even(n: i64) -> i64 requires n % 2 == 0 { n / 2 }
fn beyond<i64 N>(xs: i64[N]&) -> i64 { at(xs, N) }
fn main() {
    let two:   i64[2] = [1, 2];
    let three: i64[3] = [1, 2, 3];
    print(beyond(two), beyond(three));
    let s: Shape = Shape.Sq { n: 2 };
    print(area(s, 0), even(7));
    print(at(table, 3));
    print(last(table), before(table), past(table, 2));
}
