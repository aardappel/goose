// error: this call can only fail: same requires `x == y`, which is never so at this point
fn same(x: i64, y: i64) requires x == y { print(x); }
fn guarded(x: i64, y: i64) {
    if x != y { same(x, y); }
}
fn main() { guarded(2, 3); }
