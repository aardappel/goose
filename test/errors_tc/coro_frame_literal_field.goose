// error: missing initializer for field m of f
// A frame's literal gives the coroutine's parameters, as a struct's gives
// its fields.
coro fn f(n: i64, m: i64) yield i64 { yield n + m; }
fn main() { var x = f { 1 }; resume(x); }
