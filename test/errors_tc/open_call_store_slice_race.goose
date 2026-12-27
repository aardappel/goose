// error: w is storage the iterations of this par for write
// The callee pointed the slice variable `w` at `out` through a reference to
// it (§§7.5, 11.3).
fn each<F: fn(i64)>(p: i64[:]&, x: i64[:]) { p = x; F(1); }

fn main() {
    var b:   i64[>..] = [3, 4, 5, 6];
    var out: i64[>..] = [1, 2, 3, 4];
    var w = b[..];
    each(w, out[..]) {
        let o = out[..];
        par for i in 4 { o[i] = w[3 - i]; }
    };
    print(out);
}
