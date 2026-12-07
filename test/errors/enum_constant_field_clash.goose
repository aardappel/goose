// error: field a of variant P.X has the name of a constant of P
enum P(a: i64) { X(1) { a: i64 }, }
fn main() {}
