// xfail: accepts-invalid
// error: cannot pop b while q is still used
// r = b[..] stores into s, which r refers to (§9.2), so the second call of
// current returns a slice of b, whatever its first call returned (§§5.1, 7.5).
fn main() {
    var a: i64[>..] = [1];
    var b: i64[>..] = [2];
    var s = a[..];
    var r: i64[:]& = s;
    fn current() -> i64[:] {
        let t = r;
        return t;
    }
    let p = current();
    r = b[..];
    let q = current();
    r = a[..];
    b.pop();
    b.push(99);
    print(p, q);
}
