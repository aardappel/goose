// error: declares no resume type, so its yields have no value to narrow
// A yield of a coroutine with no resume type has no value.
enum Ev { A, B }
coro fn f(n: i64) yield i64 { yield n as A; }
fn main() { var x = f { 1 }; resume(x); }
