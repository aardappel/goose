// xfail: stdout-O1,O2 [1]41
// `return ... from g` inside g's second result abandons the first one, and
// its own values replace both (§§7.3, 7.9).
fn fail() -> i64 { return [40], 41 from g; }
fn g() -> i64[>..], i64 { return [1, 2], fail(); }
fn main() {
    let a, b = g();
    print(a, b);
}
