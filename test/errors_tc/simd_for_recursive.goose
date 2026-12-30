// error: depth is recursive, which no inliner removes: the body of a simd for is inlined whole
// A simd for body is inlined whole (§11.3); a recursive function cannot be.
recursive fn depth(n: i64) -> i64 { if n <= 0 { 0 } else { 1 + depth(n - 1) } }
fn main() {
    var out: i64[>..] = [0, 0, 0, 0];
    simd for &o, i in out { o = depth(i); }
    print(out);
}
