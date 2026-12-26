// xfail: stdout-O0,O2 [1, 7]9
// A return inside a later result abandons the results already built, and its
// own values replace them (§7.3).
fn two(c: bool) -> i64[>..], i64 {
    return [1], if c { return [7, 8], 9; } else { 2 };
}
fn main() {
    let a, b = two(true);
    print(a, b);
}
