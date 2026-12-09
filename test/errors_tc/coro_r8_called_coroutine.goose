// error: this call of coro fn sub, which yields, stands in an argument of a call
// A call of a coroutine suspends where a yield would, and stands only where
// a yield may (R8).
coro fn sub(n: i64) -> i64 yield i64 { yield n; n }
fn add(a: i64, b: i64) -> i64 { a + b }
coro fn f(n: i64) -> i64 yield i64 { add(n, sub(n)) }
fn main() { var x = f { 1 }; resume(x); }
