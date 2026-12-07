// error: constant a of P.X is not a constant value: write a literal or a constant expression
// error: constant a of Q.X is not a constant value: write a literal or a constant expression
// error: constant b of R.X is not a constant value: write true or false
// error: constant s of T.X is not a constant value: write a string literal
// A per-variant constant's value is fixed when the program is built.
fn f() -> i64 { 1 }
var g = 1;
let name = "x";
enum P(a: i64) { X(f()), }
enum Q(a: i64) { X(g), }
enum R(b: bool) { X(1 == 1), }
enum T(s: u8[:]) { X(name), }
fn main() {}
