// xfail: typecheck call to stop requires an enclosing call of f
// Each call of stop leaves the call of f around it, whichever overload that is
// (§7.9).
fn stop() { return 7 from f; }
fn f(b: bool) -> i64 {
    stop();
    1
}
fn f(n: i64) -> i64 {
    if n == 0 { stop(); }
    n + 10
}
fn main() { print(f(true), " ", f(0), " ", f(1)); }
