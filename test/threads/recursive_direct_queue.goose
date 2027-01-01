// A tree whose nodes hold their children as fields goes through a queue whole,
// and a poll that finds nothing gives its first variant, which holds none
// (§3.4, §11.2).
import std; import os;
enum Tree { Leaf, Node { l: Tree.., v: i64, r: Tree.. } }
struct Job { n: i64, t: Tree.. }
recursive fn mk(d: i64) -> Tree.. {
    if d <= 0 { return Tree.Leaf; }
    return Tree.Node { l: mk(d - 1), v: d, r: mk(d - 2) };
}
recursive fn total(t: Tree..&) -> i64 {
    match t { Leaf => { return 1; }, Node &n => { return total(n.l) + n.v + total(n.r); } }
}
thread_fn worker(own: Job) {
    for i in 6 { let j = qget<Job>(); qput(Sum { s: total(j.t) * j.n + total(own.t) }); }
}
struct Sum { s: i64 }
fn main() {
    let none, got = qpoll<Job>();
    print(got, " ", none);
    let id = thread_spawn(worker, Job { n: 1, t: mk(3) });
    for i in 6 { qput(Job { n: i, t: mk(i) }); }
    var s = 0;
    for i in 6 { let r = qget<Sum>(); s += r.s; }
    thread_wait(id);
    let own = mk(3);
    var want = 6 * total(own);
    for i in 6 { let t = mk(i); want += i * total(t); }
    print(s == want, " ", s);
    let late, ok = qget<Job>(1);
    print(ok, " ", late.t == Tree.Leaf);
}
