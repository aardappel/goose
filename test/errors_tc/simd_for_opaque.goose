// error: twice reaches a call no inliner removes, of a recursive fn, a simd fn or one dispatched over variants
// What the body calls is inlined, and so is what that calls: a callee that
// reaches a recursive function cannot be (§11.3).
recursive fn depth(n: i64) -> i64 { if n <= 0 { 0 } else { 1 + depth(n - 1) } }
fn twice(n: i64) -> i64 { depth(n) * 2 }
fn main() {
    var out: i64[>..] = [0, 0, 0, 0];
    simd for &o, i in out { o = twice(i); }
    print(out);
}
