// par-test
// A par for inside a thread_fn worker (§11.3): the pool's threads run the
// iterations on the worker's own program instance, reading the worker's
// copy of a global, and main's par for shares the same pool. Each worker
// sends one checksum back, which the sequential loop gives too.

var scale = 3;                           // each program instance has its own copy

fn weigh(xs: const i64[:], out: distinct i64[:]) -> i64 {
    assert(out.len == xs.len);
    var total = 0;
    par for i in xs.len {
        out[i] = xs[i] * scale;
        total += out[i];
    }
    return total;
}

thread_fn worker(seed: i64) {
    scale = seed;                        // the worker's copy, not main's
    var xs: i64[>..] = [];
    for i in 100000 { xs.push((i * seed) % 1009); }
    var out: i64[>..] = [];
    out.resize(xs.len, 0);
    qput(weigh(xs, out) + out[12345]);
}

fn main() {
    var xs: i64[>..] = [];
    for i in 200000 { xs.push(i % 977); }
    var out: i64[>..] = [];
    out.resize(xs.len, 0);
    let ids = [thread_spawn(worker, 5), thread_spawn(worker, 7)];
    print(weigh(xs, out), " ", out[777], " ", scale);
    var sum = 0;
    for id in ids { sum += qget<i64>(); thread_wait(id); }
    print(sum, " ", scale);
}
