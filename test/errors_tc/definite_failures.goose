// error: this index can only fail: `xs.len < xs.len` is never so at this point
// error: this index can only fail: `i >= 0` is never so at this point (i is at most -1)
// error: this index can only fail: `i < xs.len` is never so at this point
// error: this index can only fail: `3 + 1 < xs.len` is never so at this point (3 + 1 is 4, xs.len is 3)
// error: this index can only fail: `n < grid[0].len` is never so at this point (n is at least 6, grid[0].len is 4)
// error: this slice can only fail: `n <= xs.len` is never so at this point
// error: this slice can only fail: `2 <= 1` is never so at this point
// error: this slice can only fail: `xs.len - 2 <= xs.len - 3` is never so at this point
// error: this slice can only fail: `lo >= 0` is never so at this point (lo is at most -1)
// error: this conversion can only fail: `x < nodes.len` is never so at this point
// error: this conversion can only fail: `x <= nodes.len` is never so at this point
// error: this division can only fail: `n` is always 0 at this point
// error: this remainder can only fail: `k` is always 0 at this point
// error: this division can only fail: `NONE` is always 0 at this point
// error: this push can only fail: the capacity of `a` is 2, and it would hold 3
// error: this append can only fail: the capacity of `a` is 4, and it would hold 5
// error: this resize can only fail: the capacity of `a` is 3, and it would hold 9
// error: this resize can only fail: `n >= 0` is never so at this point (n is at most -1)
// error: this resize can only fail: `5 <= a.len` is never so at this point (a.len is 2)
// error: this pop can only fail: `a` is always empty at this point
// error: this pop_n can only fail: `3 <= a.len` is never so at this point (a.len is 2)
// error: this pop_n can only fail: `n >= 0` is never so at this point (n is at most -1)
// error: this assert can only fail: `x < 3` is never so at this point (x is at least 4)
// error: this assert can only fail: `x == 2` is never so at this point (x is 1)
// error: this assert can only fail: `x != 7` is never so at this point
// error: this assert can only fail: `!(x > 7)` is never so at this point
// Each check that the text around it shows to fail whenever a run
// gets to it (§9.3). What follows one never runs, so it is not judged.
var nodes: i64[>..] = [];
let NONE = 0;
fn past(xs: i64[:]) -> i64 { xs[xs.len] }
fn before(xs: i64[:], i: i64) -> i64 { if i < 0 { return xs[i]; } 0 }
fn found(xs: i64[:]) -> i64 {
    var i = 0;
    while i < xs.len { i++; }
    xs[i]
}
fn sized(xs: i64[:]) -> i64 { assert(xs.len == 3); xs[3 + 1] }
fn cell(grid: i64[4][:], n: i64) -> i64 { if grid.len > 0 && n > 5 { return grid[0][n]; } 0 }
fn upto(xs: i64[:], n: i64) -> i64 { if n > xs.len { return xs[..n].len; } xs[2..1].len }
fn ends(xs: i64[:]) -> i64 { xs[^2..^3].len }
fn from(xs: i64[:], lo: i64) -> i64 { if lo >= 0 { 0 } else { xs[lo..].len } }
fn link(x: i64) { if x >= nodes.len { print(x as (u32 in nodes)); } }
fn bound(x: i64) { if x > nodes.len { print(x as (u32 upto nodes)); } }
fn ratio(a: i64, n: i64) -> i64 { if n == 0 { return a / n; } a }
fn stepped(a: i64) -> i64 {
    var r = a;
    let k = 4 - 4;
    if a > 1 { r %= k; }
    if a > 0 { r /= NONE; }
    r
}
fn full(x: i64) { var a: i64[..2] = [1, 2]; a.push(x); }
fn long(x: i64) { var a: i64[..4] = [1, 2]; a.append([1, 2, x]); }
fn wide() { var a: i64[..3] = [1, 2]; a.resize(9, 0); }
fn shrunk(n: i64) {
    var a: i64[>..] = [1, 2];
    if n < 0 { a.resize(n); }
    a.resize(5);
}
fn empty() { var a: i64[>..] = [1]; a.pop(); a.pop(); }
fn fewer(n: i64) {
    var a: i64[>..] = [1, 2];
    if n < 0 { a.pop_n(n); }
    a.pop_n(3);
}
fn claims(x: i64) {
    if x > 3 { assert(x >= 0 && x < 3); }
    if x < 3 { assert(x == 1 && x == 2); }
}
fn denies(x: i64) {
    if x == 7 { assert(x != 7); }
    if x > 8 { assert(!(x > 7)); }
}
fn main() {
    let xs: i64[] = [1, 2, 3];
    let grid: i64[4][] = [[1, 2, 3, 4]];
    print(past(xs), before(xs, 1), found(xs), sized(xs), cell(grid, 1), upto(xs, 1), ends(xs), from(xs, 1));
    link(1);
    bound(1);
    print(ratio(1, 1), stepped(1));
    full(1);
    long(1);
    wide();
    shrunk(1);
    empty();
    fewer(1);
    claims(1);
    denies(1);
}
