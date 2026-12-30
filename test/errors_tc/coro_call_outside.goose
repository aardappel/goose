// error: is a coro fn, which only another coro fn's body calls
// A coroutine is started with its literal and run with resume; a call of
// one is another coroutine's way of running it to its end (4.2, 4.4).
coro fn f(n: i64) yield i64 { yield n; }
fn main() { f(1); }
