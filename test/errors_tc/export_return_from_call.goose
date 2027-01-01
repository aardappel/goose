// error: export fn check: cannot use return ... from across the C boundary: it must be within a call of handler
import exception;
fn bail() { exception::throw(1); }
export fn check(n: i64) -> i64 { if n > 3 { bail(); } n }
fn main() {}
