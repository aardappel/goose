// xfail: stdout-O0,O2 [1]7
// The break's value is the block's (§6.4) and replaces the part of the inner
// return's result already built (§7.3).
fn f() -> i64[>..], i64 {
    return block { return [1], if true { break [9]; } else { 2 }; }, 7;
}
fn main() {
    let a, b = f();
    print(a, b);
}
