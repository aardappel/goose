// error: yields while a defer is pending
// A defer runs when its block ends, which for a block with a yield in it is
// in a later resume, or never (R5).
coro fn f(n: i64) yield i64 {
    defer print("bye");
    yield n;
}
fn main() { var x = f { 1 }; resume(x); }
