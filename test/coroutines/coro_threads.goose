// A flat frame crosses threads (coroutines.md 4.9): a frame whose parameters
// are flat is a queue message like any other value, and the worker that
// takes a suspended one resumes its copy from where the sender's stands.
import os;

enum Ev { Go { n: i64 }, Stop }

coro fn adder(base: i64) -> i64 yield i64 resume Ev {
    var sum = base;
    loop {
        match yield sum as (Go, Stop) {
            Go g => { sum += g.n; },
            Stop => { return sum; },
        }
    }
}

struct Job { id: i64, task: adder }
struct Done { id: i64, total: i64 }

thread_fn worker(steps: i64) {
    loop {
        var j = qget<Job>();
        guard j.id >= 0 else { break; }
        for i in steps { resume(j.task, Ev.Go { n: i + 1 }); }
        resume(j.task, Ev.Stop);
        qput(Done { id: j.id, total: result(j.task) });
    }
}

fn main() {
    thread_spawn(worker, 3);
    var mine = adder { 100 };
    let s0, m0 = resume(mine, Ev.Stop);
    let s1, m1 = resume(mine, Ev.Go { n: 5 });
    qput(Job { id: 1, task: mine });              // suspended at 105
    qput(Job { id: 2, task: adder { 7 } });       // not started
    var totals: i64[3] = [0; 3];
    for i in 2 {
        let d = qget<Done>();
        totals[d.id] = d.total;
    }
    qput(Job { id: -1, task: adder { 0 } });
    // The sender's frame is where it was.
    let s2, m2 = resume(mine, Ev.Stop);
    print(s0, " ", s1, " ", m2, " ", result(mine), " ", totals[1], " ", totals[2]);
}
