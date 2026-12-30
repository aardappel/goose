// error: declares no resume type: resume(frame) takes no value
// And one that declares none is resumed with nothing.
coro fn f(n: i64) yield i64 { yield n; }
fn main() { var x = f { 1 }; resume(x, 5); }
