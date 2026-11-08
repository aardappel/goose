// error: break cannot leave the body of a simd for
fn main() {
    var out: i64[>..] = [1, 2, 3, 4];
    simd for &x, i in out { if i == 2 { break; } x = x * 2; }
    print(out);
}
