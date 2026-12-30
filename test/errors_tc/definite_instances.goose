// error: this index can only fail: `N - 1 >= 0` is never so at this point (N - 1 is -1)
// error: in fn last(i64[0]&)
// error: in fn outer(i64[0]&)
// error: this assert can only fail: `N <= 4` is never so at this point (N is 5)
// error: in fn small(i64[5]&)
// error: this index can only fail: `2 < xs.len` is never so at this point (xs.len is 2)
// error: in const for constant entry 2 (2)
// error: this index can only fail: `xs.len < xs.len` is never so at this point
// error: in fn twice
// error: this index can only fail: `xs.len < xs.len` is never so at this point
// error: this index can only fail: `2 < xs.len` is never so at this point (xs.len is 2)
// error: in fn third(i64[2]&, i64)
// error: this index can only fail: `v.a.len - 2 >= 0` is never so at this point (v.a.len - 2 is -1)
// error: in fn format(u8[>..]&, Vec<i64[1]&>&)
// error: this index can only fail: `a.len < a.len` is never so at this point
// error: in fn ends(ends<i64[1]&>&)
// error: this index can only fail: `2 < e.len` is never so at this point (e.len is 2)
// error: in thread_fn work(i64)
// Each specialization and each expansion is judged by itself (§9.3): one
// that can only fail is an error where the others succeed. The error in a
// block names the function that runs it.
fn last<i64 N>(xs: i64[N]&) -> i64 { xs[N - 1] }
fn outer<i64 N>(xs: i64[N]&) -> i64 { last(xs) }
fn small<i64 N>(xs: i64[N]&) -> i64 { assert(N <= 4); N }
fn twice<F>() { F(); F(); }
fn blocks(two: i64[2]&) { twice() { let xs = two[..]; print(xs[xs.len]); }; }
// An instance's constants decide a condition, or have no part in what fails.
fn third<i64 N>(xs: i64[N]&, n: i64) {
    if n > 7 { print(xs[xs.len]); }
    let big = N > 1;
    if big { print(xs[2]); }
}
// What a print, a resume and a thread's start get to.
struct Vec<T> { a: T }
fn format<T>(out: u8[>..]&, v: Vec<T>&) { format(out, v.a[v.a.len - 2]); }
coro fn ends<T>(a: T) yield i64 { yield a[a.len]; }
thread_fn work(n: i64) { let e = [1, 2]; print(e[2]); }
fn starts(one: i64[1]&) {
    print(Vec { one });
    var g = ends { one };
    let v, more = resume(g);
    print(v, more);
    thread_wait(thread_spawn(work, 1));
}
fn main() {
    let none: i64[0] = [];
    let two: i64[2] = [1, 2];
    let five: i64[5] = [1, 2, 3, 4, 5];
    print(outer(two), outer(none), small(two), small(five));
    blocks(two);
    third(two, 1);
    let one: i64[1] = [1];
    starts(one);
    let xs: i64[] = [1, 2];
    const for <k> in [1, 2] { print(xs[k]); }
}
