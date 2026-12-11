// error: integer generic parameter N is a value, not a type
fn invalid<i64 N>(a: N) -> i64 { 0 }
fn main() { print(invalid(3)); }
