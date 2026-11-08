// error: xs may alias a parameter, which the iterations of this par for write
// The same array as both arguments: iteration i reads what iteration i + 1
// writes (§11.3). Distinct arguments specialize the function apart.
fn shift(xs: const i64[:], out: i64[:]) {
    par for &o, i in out { o = xs[(i + 1) % xs.len]; }
}
fn main() {
    var a: i64[>..] = [1, 2, 3, 4];
    shift(a, a);
    print(a);
}
