// error: thread programs may access only flat globals
// error: V holds references (reached from thread_fn worker)
// A is a `let` of a type that is not const, so its contents may be written
// (§9.5), and a view of it would let the worker read the spawning program's
// storage rather than a copy of its own (§11.2).
let A = [1, 2];
let V: const i64[:] = A;
thread_fn worker() { print(V[1]); }
fn main() { thread_wait(thread_spawn(worker)); }
