// error: coro fn f is called while its own frame is being laid out
// A coroutine's frame holds the frames of the coroutines it calls, so it
// cannot call itself (§7.16).
coro fn f(n: i64) yield i64 { yield n; if n > 0 { f(n - 1); } }
fn main() { var x = f { 1 }; resume(x); }
