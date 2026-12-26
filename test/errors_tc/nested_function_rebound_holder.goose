// error: cannot pop b while q is still used
// As nested_function_rebound_slot, with the slice in a struct r refers to: the
// second call of current returns a slice of b (§§5.1, 7.5).
struct Holder { s: i64[:] }
fn main() {
    var a: i64[>..] = [1];
    var b: i64[>..] = [2];
    var h = Holder { a[..] };
    var r: Holder& = h;
    fn current() -> i64[:] {
        let t = r.s;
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
