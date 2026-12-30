// error: yields no value here: an earlier yield gave none
// Without a declared yield type the first yield decides whether there is one.
coro fn f(n: i64) resume i64 { yield; yield n; yield; }
fn main() { var x = f { 1 }; resume(x, 1); }
