// error: variant P.X gives no value to constant a, which has no default
enum P(a: i64, b: i64 = 2) { X, }
fn main() {}
