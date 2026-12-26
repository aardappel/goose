// error: parameter out of shift is distinct, but this call may hand it the storage of xs too
// A distinct parameter is checked where the function is called (§7.1): the
// same array as both arguments is refused there, and the body reads xs freely.
fn shift(xs: const i64[:], out: distinct i64[:]) {
    par for &o, i in out { o = xs[(i + 1) % xs.len]; }
}
fn main() {
    var a: i64[>..] = [1, 2, 3, 4];
    shift(a, a);
    print(a);
}
