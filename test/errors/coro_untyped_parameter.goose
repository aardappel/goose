// error: coro fn parameter n needs a type
// The parameters are the fields of the frame, so each has a type.
coro fn f(n) yield i64 { yield n; }
fn main() { }
