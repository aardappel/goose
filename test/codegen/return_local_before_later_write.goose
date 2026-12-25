// xfail: stdout-O0,O2 [3] 5
// A return's values are evaluated left to right (§2), so the first is a as it
// was before the block wrote it (§7.3).
fn f() -> i64[>..], i64 {
    var a: i64[>..] = [1];
    return a, block { a[0] = 3; 5 };
}
fn main() {
    let a, b = f();
    print(a, " ", b);
}
