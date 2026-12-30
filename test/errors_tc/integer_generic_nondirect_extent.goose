// error: an integer generic array extent must be a direct parameter name
fn invalid<i64 N>(a: i64[N + 1]) -> i64 { N }
fn main() { print(invalid([1, 2])); }
