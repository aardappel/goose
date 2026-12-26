// xfail: stdout-O0,O2 6
// A `defer` body reads variables as they are at the exit (§6.6), so q is b
// there, and b.clear() shortens q.
fn main() {
    var a: i64[>..] = [1, 2, 3];
    var b: i64[>..] = [4, 5, 6];
    var r .= a;
    defer {
        let q .= r;
        let i = q.len - 1;
        if i >= 0 {
            b.clear();
            b.push(0);
            print(q[i]);
        }
    }
    r .= b;
}
