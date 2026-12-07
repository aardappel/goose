// error: constant a of enum P has type S: a constant is an integer, a float, a bool or a u8[:] string
// A constant's value lives in a table, so it is a scalar or a string.
struct S { x: i64 }
enum P(a: S) { X(S { 1 }), }
fn main() {}
