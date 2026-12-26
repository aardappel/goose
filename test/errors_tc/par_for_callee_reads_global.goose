// error: sum_g reads g, which may alias parameter a, which the iterations of this par for write
// As par_for_callee_reads_written.goose, for a global: the parameter the loop
// writes may be a view of the global the function reads, and here is.
var g: i64[>..] = [1, 2, 3, 4];
fn sum_g() -> i64 {
    var s = 0;
    for v in g { s += v; }
    return s;
}
fn fill(a: i64[:]) {
    par for j in a.len { a[j] = sum_g(); }
}
fn main() {
    fill(g);
    print(g);
}
