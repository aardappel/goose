// error: expected a value of type i64, got const u8[:]
// A yield's value is of the declared yield type.
coro fn f(n: i64) yield i64 { yield "no"; }
fn main() { var x = f { 1 }; resume(x); }
