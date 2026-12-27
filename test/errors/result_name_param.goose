// error: result n has the name of a parameter (§7.3)
fn f(n: i64) -> n: i64 { n }
fn main() { print(f(1)); }
