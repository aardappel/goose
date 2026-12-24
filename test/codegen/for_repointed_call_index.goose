// xfail: stdout-O0,O1,O2 [3, 4] 1
// The index is evaluated once, and r is loaded again on every iteration, also
// where the index is a call (§6.5).
fn main() {
    var calls = 0;
    fn one() -> i64 { calls++; return 1; }
    var a: i64[2][>..] = [[1, 2], [3, 4]];
    var b: i64[2][>..] = [[5, 6], [7, 8]];
    var r .= a;
    var seen: i64[>..] = [];
    for x in r[one()] {
        r .= b;
        seen.push(x);
    }
    print(seen, " ", calls);
}
