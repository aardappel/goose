// xfail: invalid-c
// A call that does not return may be the value of a block (§7.3), here of the
// right operand of `+=`.
fn stop() -> i64 { abort("stopped"); }
fn main() {
    var n = 5;
    n += block { stop() };
    print(n);
}
