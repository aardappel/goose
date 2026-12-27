// error: coro fn cannot have an ensures clause: no call waits for its return (§7.18)
coro fn upto_n(n: i64) yield i64 ensures n > 0 { for i in n { yield i; } }
fn main() { }
