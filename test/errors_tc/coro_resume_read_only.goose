// error: resume runs the frame it is given and stores into it: this f is read-only
// A resume writes the frame: it needs a writable one.
coro fn f(n: i64) yield i64 { yield n; }
fn run(x: const f&) { resume(x); }
fn main() { var x = f { 1 }; run(x); }
