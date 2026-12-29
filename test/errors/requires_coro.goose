// error: coro fn cannot have a requires clause: no call runs its body (§7.17)
coro fn upto_n(n: i64) yield i64 requires n > 0 { for i in n { yield i; } }
fn main() { }
