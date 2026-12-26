// xfail: stdout-O0,O2 [1, 2, 5]6
// A break inside a later result leaves the return, which abandons the results
// already built (§7.3): the return after the loop starts anew.
fn f() -> i64[>..], i64 {
    loop {
        return [1, 2], if true { break; } else { 3 };
    }
    return [5, 5, 5], 6;
}
fn main() {
    let a, b = f();
    print(a, b);
}
