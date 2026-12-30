// xfail: accepts-invalid
// error: cannot pop b while r is still used
// The loop loads s again on every iteration (§6.5), so from the second one on
// x refers into b, and r may too (§5.1).
fn last(a: i64[:], b: i64[:]) -> i64& {
    var s = a;
    for &x, i in s {
        if i == 1 { return x; }
        s = b;
    }
    return a[0];
}
fn main() {
    var a: i64[>..] = [1, 2];
    var b: i64[>..] = [3, 4];
    let r .= last(a, b);
    b.pop();
    b.push(9);
    print(r);
}
