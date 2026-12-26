// error: variable NAMES may be used before it is assigned: globals initialize in declaration order
// A's initializer spawns the worker, which copies the globals as they are
// then (§11.2), before NAMES has its value.
let A = start();
let NAMES = ["ada", "grace"];
fn start() -> i64 { thread_wait(thread_spawn(worker)); 1 }
thread_fn worker() { print(NAMES[0]); }
fn main() { print(A); }
