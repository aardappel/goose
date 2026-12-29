// error: cannot pop b while q is still used
// As nested_function_rebound_holder, with the struct itself copied out of what
// r refers to (§§5.1, 7.5).
struct Holder { s: i64[:] }
fn main() {
    var a: i64[>..] = [1];
    var b: i64[>..] = [2];
    var h = Holder { a[..] };
    var r: Holder& = h;
    fn current() -> Holder {
        let t = r;
        return t;
    }
    let p = current();
    r = Holder { b[..] };
    let q = current();
    r = Holder { a[..] };
    b.pop();
    b.push(99);
    print(p, q);
}
