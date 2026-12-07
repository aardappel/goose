// error: variant P.X gives 2 values to the 1 constants of P
enum P(a: i64) { X(1, 2), }
fn main() {}
