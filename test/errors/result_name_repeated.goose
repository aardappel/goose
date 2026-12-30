// error: duplicate result name: a
fn f(n: i64) -> a: i64, a: i64 { return n, n; }
fn main() { let x, y = f(1); print(x + y); }
