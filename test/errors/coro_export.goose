// error: export fn cannot be a coro fn: C has no frame to resume it with
// An export is called from C.
export coro fn f(n: i64) yield i64 { yield n; }
fn main() { }
