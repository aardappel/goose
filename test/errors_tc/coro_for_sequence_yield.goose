// error: a for loop's sequence or bounds cannot yield
// A loop's sequence and bounds are read once, before the first iteration.
coro fn f(n: i64) yield i64 resume i64 { for i in yield n { yield i; } }
fn main() { var x = f { 1 }; resume(x, 1); }
