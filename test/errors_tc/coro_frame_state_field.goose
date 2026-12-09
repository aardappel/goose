// error: struct f has no field state
// A frame's fields are the coroutine's parameters: where its body stands
// and the locals it keeps are not the program's to read.
coro fn f(n: i64) yield i64 { yield n; }
fn main() { var x = f { 1 }; print(x.n, x.state); }
