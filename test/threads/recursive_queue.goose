// A tree in one array holds no references, so it goes through a queue and into
// a worker's arguments whole (§3.4, §11.2).
import std; import os;
struct T { v: i64, sub: T[] }
struct Job { t: T }
recursive fn mk(n: i64) -> T { return T { v: n, sub: build<T>() { o => for i in n { o.push(mk(i)); } } }; }
recursive fn total(t: T&) -> i64 { var s = t.v; for x in t.sub { s += total(x); } return s; }
thread_fn worker(own: T) { for i in 6 { let j = qget<Job>(); qput(Sum { s: total(j.t) + total(own) }); } }
struct Sum { s: i64 }
fn main() {
    let id = thread_spawn(worker, mk(2));
    for i in 6 { qput(Job { t: mk(i) }); }
    var s = 0;
    for i in 6 { let r = qget<Sum>(); s += r.s; }
    var want = 0; for i in 6 { let t = mk(i); want += total(t); }
    thread_wait(id); let own = mk(2); want += 6 * total(own); print(s == want, " ", s);
}
