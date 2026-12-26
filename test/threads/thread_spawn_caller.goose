// A worker may call the function that spawned it, which needs no `recursive`:
// the two run on different threads, so neither is on the other's call path
// (§11.2). The first is spawned by a global's initializer, and reads a global
// that has its value by then.
let base = 10;
let first = count_down(1);

fn count_down(n: i64) -> i64 {
    if n > 0 { thread_wait(thread_spawn(worker, n - 1)); }
    print("done ", base + n);
    n
}

thread_fn worker(n: i64) { count_down(n); }

fn main() {
    print("first ", first);
    count_down(2);
}
