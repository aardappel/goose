// error: resume takes a frame in storage
// A frame is resumed where it lives, which the resume updates.
coro fn f(n: i64) yield i64 { yield n; }
fn main() { resume(f { 1 }); }
