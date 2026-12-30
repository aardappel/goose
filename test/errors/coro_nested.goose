// error: coro fn must be declared at top level
// A coroutine's frame type is a top-level declaration.
fn main() {
    coro fn f(n: i64) yield i64 { yield n; }
}
