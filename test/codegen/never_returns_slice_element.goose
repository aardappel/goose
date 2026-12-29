// xfail: invalid-c
// A call that does not return may stand where an element is initialized (§7.3),
// also in an array that a slice parameter takes.
fn stop() -> i64 { abort("stopped"); }
fn count(s: const i64[:]) -> i64 { return s.len; }
fn main() { print(count([1, stop()])); }
