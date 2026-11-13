// error: enum Ev has no variant Nope
// The answers a yield lists are variants of the resume type.
enum Ev { A, B }
coro fn f(n: i64) yield i64 resume Ev { let a = yield n as Nope; }
fn main() { var x = f { 1 }; resume(x, Ev.A); }
