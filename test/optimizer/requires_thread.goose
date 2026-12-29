// A thread's entry point checks its `requires` clause (§7.17) itself, on the
// thread: no call of it is judged.

var table: i64[>..] = [1, 2, 3];
thread_fn worker(n: i64) requires n > 0 && n <= table.len { // abort:keep
    var t = 0;
    for i in n { t += table[i]; } // bce:elide
    print("worker ", t);
}

fn main() {
    thread_wait(thread_spawn(worker, 3));
}
