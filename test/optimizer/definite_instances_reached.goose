// all-levels
// What an instance's constants make impossible is no error (§9.3) where the
// instance need not get there: each function works for every length it is
// called with, and would fail there if it ran all of its body.
import std;

// Loops that do nothing for one element or none leave what they write alone.
fn sort<i64 N>(xs: i64[N]&) {
    for i in N {
        var m = i;
        for j in i + 1..N { if xs[j] < xs[m] { m = j; } }
        if m != i { let t = xs[i]; xs[i] = xs[m]; xs[m] = t; }
    }
}
fn best(xs: i64[0]&) -> i64 {
    var at = -1;
    var n = 0;
    for x, i in xs { at = i; }
    while n < xs.len { at = n; n++; }
    loop { if n >= xs.len { break; } at = n; n++; }
    if at >= 0 { return xs[at]; }
    at
}

// A condition can be a name, or something else than a comparison.
fn second<i64 N>(xs: i64[N]&) -> i64 {
    let big = N > 1;
    let more = xs.len > 1 && big;
    if !big { return 0; }
    if more { return xs[1]; }
    1
}
fn find<i64 N>(xs: i64[N]&, x: i64) -> i64 { for y, i in xs { if y == x { return i; } } -1 }
fn is_empty(xs: i64[:]) -> bool { xs.len == 0 }
fn mixed<i64 N>(xs: i64[N]&, x: i64) -> i64 {
    var t = 0;
    for i in min(N, 3) { t += xs[i]; }
    let at = find(xs, x);
    if at >= 0 { t += xs[at] * 100; }
    if is_empty(xs[..]) { return t; }
    t + xs[0]
}
fn each<F>(n: i64) { for i in n { F(i); } }
fn blocks<i64 N>(xs: i64[N]&) -> i64 {
    var t = 0;
    each(xs.len) { i => t += xs[N - 1 - i]; }
    each(xs.len) { i => if i == 0 { return t + xs[0]; } }
    each(1 - xs.len) { i => return -1; }
    xs[N - 1]
}

// Not where all that would run it is ruled out: a print, a coroutine, a
// thread's start.
struct Vec<T> { a: T }
fn format<T>(out: u8[>..]&, v: Vec<T>&) { format(out, v.a[v.a.len - 2]); }
fn show<T>(v: Vec<T>&) { if v.a.len > 1 { print(v); } else { print("short"); } }
coro fn ends<T>(a: T) yield i64 { yield a[0]; yield a[a.len - 2]; }
fn run<T>(a: T&) {
    if a.len > 1 { var g = ends { a }; loop { let v, more = resume(g); if !more { break; } print("end ", v); } } else { print("no ends"); }
}
let THREADS = false;
thread_fn work(n: i64) { let e = [1, 2]; print(e[e.len]); }

// A deferred body does not run where the program ends.
fn finish<i64 N>(xs: i64[N]&) {
    defer { print("last ", xs[N - 1]); }
    if N == 0 { print("nothing"); exit(0); }
    print("finish");
}

fn main() {
    var one: i64[1] = [7];
    var three: i64[3] = [5, 9, 2];
    let none: i64[0] = [];
    sort(one);
    sort(three);
    print(one, " ", three, " ", best(none));
    print(second(none), " ", second(one), " ", second(three));
    print(mixed(none, 1), " ", mixed(one, 7), " ", mixed(three, 9));
    print(blocks(none), " ", blocks(one), " ", blocks(three));
    let v1 = Vec { one };
    let v3 = Vec { three };
    show(v1);
    show(v3);
    run(one);
    run(three);
    if THREADS { thread_wait(thread_spawn(work, 1)); }
    finish(three);
    finish(none);
}
