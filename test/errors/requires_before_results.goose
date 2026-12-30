// error: a requires clause follows the function's results (§7.17)
fn half(n: i64) requires n > 0 -> i64 { n / 2 }
fn main() { print(half(2)); }
