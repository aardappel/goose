// error: return from frame: no enclosing call of frame on this compile-time call path
// The spawn stands in a call of frame, but the worker runs outside it (§11.2).
fn frame<F>() { F(); }
thread_fn worker(n: i64) { if n > 0 { return from frame; } }
fn main() { frame() { thread_wait(thread_spawn(worker, 1)); }; }
