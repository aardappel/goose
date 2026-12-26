// error: call to helper requires an enclosing call of frame (it does `return ... from frame`)
// main's call of helper within frame checks helper first, and the worker
// reuses that check, but it runs outside frame (§11.2).
fn frame<F>() { F(); }
fn helper(n: i64) { if n > 0 { return from frame; } }
thread_fn worker(n: i64) { helper(n); }
fn main() { frame() { helper(0); thread_wait(thread_spawn(worker, 1)); }; }
