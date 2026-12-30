// error: an ensures clause compares with ==, not = (§7.18)
fn one() -> r: i64 ensures r = 1 { 1 }
fn main() { print(one()); }
