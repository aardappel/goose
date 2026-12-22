// error: parameter out of shift is distinct, but this call may hand it storage that v holds a reference or slice into
// A distinct parameter's storage is not what another argument leads to
// either (§7.1): v names a slice variable that views a.
fn shift(out: distinct i64[:], v: const i64[:]&) {
    par for &o, i in out { o = v[(i + 1) % v.len] + 1; }
}

fn main() {
    var a: i64[>..] = [1, 2, 3, 4];
    var v: const i64[:] = a;
    shift(a, v);
    print(a);
}
