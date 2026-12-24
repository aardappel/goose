// xfail: stdout-O0,O2 7
// `return ... from f` leaves the innermost call of any overload of f (§7.9):
// here f(true), though f(i64) calls stop too.
fn stop() { return 7 from f; }
fn f(b: bool) -> i64 {
    stop();
    1
}
fn f(n: i64) -> i64 {
    if n == 0 { stop(); }
    f(true) + 10
}
fn main() { print(f(1)); }
