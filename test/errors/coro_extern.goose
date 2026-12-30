// error: extern fn cannot be a coro fn: it has no body to suspend
// An extern fn is C's.
extern coro fn f(n: i64) -> i64;
fn main() { }
