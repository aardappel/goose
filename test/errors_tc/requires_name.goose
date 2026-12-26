// error: unknown identifier: m
fn f(n: i64) requires n > m { let m = 1; print(n + m); }
fn main() { f(1); }
