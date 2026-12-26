// error: xs may alias a, which the iterations of this par for write
// As par_for_alias_enclosing_nested, the other way around: the variable of
// the function around is written, the parameter read.
fn main() {
    var a: i64[>..] = [1, 2, 3, 4];
    fn shift(xs: const i64[:]) {
        par for i in a.len { a[i] = xs[(i + 1) % xs.len] + 1; }
    }
    shift(a);
    print(a);
}
