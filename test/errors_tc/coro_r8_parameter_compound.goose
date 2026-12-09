// error: or a compound one to a parameter
// A compound assignment reads its target once the coroutine is resumed, which
// for a `var` parameter is whatever the frame's owner left there (R8).
coro fn f(var n: i64) yield i64 resume i64 { n += yield 1; }
fn main() { var x = f { 1 }; resume(x, 1); }
