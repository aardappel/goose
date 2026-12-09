// error: `as` names variants of the resume type, and i64 is not an enum
// Which is an enum where a yield lists any.
coro fn f(n: i64) yield i64 resume i64 { let a = yield n as Big; }
fn main() { var x = f { 1 }; resume(x, 1); }
