// error: a requires clause compares with ==, not = (§7.17)
fn one(n: i64) requires n = 1 { print(n); }
fn main() { one(1); }
