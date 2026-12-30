// error: is already declared: a coroutine's name is its frame's type, so it has no overloads
// A coroutine's name is its frame's type, so two coroutines cannot share one.
coro fn f(n: i64) yield i64 { yield n; }
coro fn f(n: bool) yield i64 { yield 1; }
fn main() { }
