// error: resume takes a coroutine's frame, which a coro fn's literal makes, not a S
// resume runs a frame, a value of a coro fn's type.
struct S { n: i64 }
fn main() { var s = S { 1 }; resume(s); }
