// error: an ensures clause follows the function's results (§7.18)
fn half(n: i64) ensures n > 0 -> i64 { n / 2 }
fn main() { print(half(2)); }
