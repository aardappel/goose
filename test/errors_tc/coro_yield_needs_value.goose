// error: coro fn f yields a i64: this yield needs a value
// Every yield of a coroutine with a yield type gives a value.
coro fn f(n: i64) yield i64 { yield; }
fn main() { var x = f { 1 }; resume(x); }
