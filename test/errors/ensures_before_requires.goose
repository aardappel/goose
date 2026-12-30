// error: a function's requires clause is written before its ensures clause (§7.18)
fn f(n: i64) ensures n > 0 requires n > 0 { print(n); }
fn main() { f(1); }
