// error: cannot infer integer generic parameter N
fn capacity<i64 N>() -> i64 { N }
fn main() { print(capacity()); }
