// error: a defer body cannot yield
// A defer's body runs as its block is left, where nothing can suspend.
coro fn f(n: i64) yield i64 { defer { yield n; } }
fn main() { var x = f { 1 }; resume(x); }
