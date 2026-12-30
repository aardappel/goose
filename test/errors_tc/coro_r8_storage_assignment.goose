// error: this yield stands in an assignment to storage
// The place assigned to is resolved before the value (R8): a yield's value is
// assigned to a local, which waits in the frame.
struct P { x: i64 }
coro fn f(p: P&) yield i64 resume i64 { p.x = yield 1; }
fn main() { var p = P { 0 }; var x = f { p }; resume(x, 1); }
