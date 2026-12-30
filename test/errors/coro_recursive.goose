// error: coro fn cannot be recursive: its frame holds its whole call tree
// A coroutine's frame is of a fixed size (2.2).
recursive coro fn f(n: i64) yield i64 { yield n; }
fn main() { }
