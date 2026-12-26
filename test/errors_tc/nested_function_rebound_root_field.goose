// error: cannot pop b while q is still used
// As nested_function_rebound_slot, with the slice in a root struct's field,
// which current reads by its owner's name (§§3.2, 7.5).
root struct Owner { s: i64[:], xs: i64[>..] }
fn main() {
    var a: i64[>..] = [1];
    var b: i64[>..] = [2];
    var o = Owner { a[..], [] };
    fn current() -> i64[:] { return o.s; }
    let p = current();
    o.s = b[..];
    let q = current();
    o.s = a[..];
    b.pop();
    b.push(99);
    print(p, q);
}
