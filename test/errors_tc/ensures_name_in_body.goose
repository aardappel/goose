// error: unknown identifier: r
fn f() -> r: i64 ensures r > 0 { r }
fn main() { print(f()); }
