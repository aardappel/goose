// error: a is storage the iterations of this par for write
// A read inside an inner marked loop is a read of the outer loop's body:
// the inner loop sums all of `a` while other iterations of the outer loop
// write their elements of it (§11.3).
fn sums(a: i64[:]) {
    par for j in a.len {
        var s = 0;
        simd for i in a.len { s += a[i]; }
        a[j] = s;
    }
}
fn main() {
    var a: i64[>..] = [1, 2, 3, 4];
    sums(a);
    print(a);
}
