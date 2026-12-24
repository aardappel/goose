// xfail: stdout-O0 [[7]]
// r[0] refers to g (§§3.8, 4.1), so rendering r shows what f pushed to g just
// before (§3.7).
fn main() {
    var g: i64[>..]     = [7];
    var r: i64[>..]&[1] = [g];
    fn f() {
        g.push(8);
        print(r);
    }
    f();
}
