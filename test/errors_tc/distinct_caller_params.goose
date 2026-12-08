// error: both arguments are parameters of the calling function, and neither is distinct
// Two parameters of the caller may be one array at some call of the caller,
// so handing them to a distinct parameter needs one of them distinct too
// (§7.1): the obligation moves up to the caller's calls.
fn shift(xs: const i64[:], out: distinct i64[:]) {
    par for &o, i in out { o = xs[(i + 1) % xs.len]; }
}
fn twice(xs: const i64[:], out: i64[:]) {
    shift(xs, out);
    shift(xs, out);
}
fn main() {
    var a: i64[>..] = [1, 2, 3, 4];
    var b: i64[>..] = [0, 0, 0, 0];
    twice(a, b);
    print(b);
}
