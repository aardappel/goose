// error: abortfree fn share may abort: nothing shows n != 0
// error: abortfree fn half may abort: nothing shows d != -1, by which i64.min has no quotient
// error: abortfree fn wrap may abort: nothing shows n != 0
// A divisor that may be 0, and one that may be -1 below an i64 that may be the
// one with no negation (§7.19).
abortfree fn share(sum: i64, n: i64) -> i64 { sum / n }
abortfree fn half(x: i64, d: i64) -> i64 {
    if d == 0 { return 0; }
    x / d
}
abortfree fn wrap(x: i64, n: i64) -> i64 {
    var at = x;
    at %= n;
    at
}
fn main() {
    let v = [7, 2, 5];
    let n = hardware_threads();
    print(share(v[0], v[1] - n), half(v[0], v[2] - n), wrap(v[0], n - 1));
}
