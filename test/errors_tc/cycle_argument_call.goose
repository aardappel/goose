// xfail: accepts-invalid
// error: f calls into its recursive cycle
// The slot of use's parameter is taken before its argument runs, as a local
// is before its initializer (§7.8), so every activation would hold one.
fn use(a: i64[>..]) { print(a); }
fn make(n: i64) -> i64[>..] { return [n]; }
recursive fn f(n: i64) -> i64 {
    if n > 0 { use(make(f(n - 1))); }
    return n;
}
fn main() { f(2); }
