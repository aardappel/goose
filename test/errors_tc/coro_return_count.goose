// error: returning 2 value(s), coro fn f has 1 result(s)
// A return gives the results the coroutine declares.
coro fn f(n: i64) -> i64 yield i64 { yield n; return n, n; }
fn main() { var x = f { 1 }; resume(x); }
