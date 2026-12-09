// error: thread_fn parameters must be flat
// A linear value is not flat: the worker could not release into the
// spawning program's pool.
thread_fn worker(h: linear u64) {}
fn main() {}
