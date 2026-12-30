// error: sum_all reads a, which is storage the iterations of this par for write
// What a function called from the body names of the captured variables,
// the body reads at the call (§11.3): `sum_all` reads all of `a` while other
// iterations write their elements of it.
fn fill(a: i64[:]) {
    fn sum_all() -> i64 {
        var s = 0;
        for v in a { s += v; }
        return s;
    }
    par for j in a.len { a[j] = sum_all(); }
}
fn main() {
    var a: i64[>..] = [1, 2, 3, 4];
    fill(a);
    print(a);
}
