// runtime-debug: a coroutine's body names globals declared after it (coroutines.md 4.11).
// A frame is laid out where its type is first needed, here by the first
// global, which is before the pool the acceptor fills and the counters both
// coroutines write are initialized: the layout is of what the body may do
// in any resume, so it takes the globals as they are declared, and each
// resume is checked where it is written.

struct Stats { served: i64, spawned: i64 }

coro fn worker(id: i64) yield i64 {
    stats.served += 1;
    yield id;
    log.push(id);
}

// Starts workers in the pool declared below.
coro fn acceptor(n: i64) yield i64 {
    for i in n {
        workers.push(worker { i * 10 });
        stats.spawned += 1;
        yield workers.len;
    }
}

var first: acceptor = acceptor { 2 };
var workers: worker[>..] = [];
var stats: Stats = Stats { served: 0, spawned: 0 };
var log: i64[>..] = [];

fn main() {
    loop {
        let n, more = resume(first);
        guard more else { break; }
    }
    for &w in workers {
        let id, more = resume(w);
        let id2, more2 = resume(w);
        print(id, " ", more, " ", more2);
    }
    print(stats.served, " ", stats.spawned, " ", log.len);
}
