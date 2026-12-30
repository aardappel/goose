// error: coro fn b is called while its own frame is being laid out
// Nor through another coroutine (§7.16).
coro fn a(n: i64) yield i64 { yield n; if n > 0 { b(n - 1); } }
coro fn b(n: i64) yield i64 { yield n; if n > 0 { a(n - 1); } }
fn main() { var x = a { 1 }; resume(x); }
