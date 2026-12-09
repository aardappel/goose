// error: coro fn f has no result: it declares none after `->`
// result() reads what a coroutine returned, where it declares a result.
coro fn f(n: i64) yield i64 { yield n; }
fn main() { var x = f { 1 }; resume(x); print(result(x)); }
