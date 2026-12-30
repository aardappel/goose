// error: coro fn f can finish without its result
// A coroutine with a result returns one on every path.
coro fn f(n: i64) -> i64 yield i64 { yield n; }
fn main() { var x = f { 1 }; resume(x); }
