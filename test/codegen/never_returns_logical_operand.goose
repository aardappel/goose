// xfail: invalid-c
// A call that does not return and declares a bool may be the left operand of
// `||` (§7.3), whose right operand then never runs.
fn stop(s: i64[:]) -> bool { abort("stopped"); }
fn many(s: i64[:]) -> bool { return s.len > 1; }
fn main() {
    var v: i64[>..] = [1];
    print(stop(v) || many(v));
}
