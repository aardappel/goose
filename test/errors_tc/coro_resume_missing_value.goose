// error: declares `resume i64`: resume(frame, value) passes it one
// A coroutine that declares a resume type is resumed with a value of it.
coro fn f(n: i64) yield i64 resume i64 { let a = yield n; print(a); }
fn main() { var x = f { 1 }; resume(x); }
