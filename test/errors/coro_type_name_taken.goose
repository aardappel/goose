// error: declares a type of its name, its frame, and that type name is already declared
// Nor a coroutine and a type.
struct f { n: i64 }
coro fn f(n: i64) yield i64 { yield n; }
fn main() { }
