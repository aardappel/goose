// error: this call can only fail: need requires `k > 0` (here `N > 0`)
// error: in fn use(i64[0]&)
// error: in fn outer(i64[0]&)
// error: this call can only fail: choose requires `n > 0` (here `0 > 0`)
// error: in fn pick(i64, bool)
// error: in const for constant entry 2 (0)
// A successful sibling, even one selecting an overload with no clause,
// cannot excuse a call that always fails in this specialization.
fn need(k: i64) requires k > 0 { print(k); }
fn use<i64 N>(xs: i64[N]&) { need(N); }
fn outer<i64 N>(xs: i64[N]&) { use(xs); }
fn choose(x: i64, n: i64) requires n > 0 { print(x); }
fn choose(x: bool, n: i64) { print(x); }
fn pick<T>(x: T, act: bool) { if act { choose(x, 0); } }
fn main() {
    let none: i64[0] = [];
    let one: i64[1] = [0];
    outer(one);
    if false { use(none); }
    outer(none);
    pick(false, true);
    // The value passed here is not known inside pick.
    let i = 1;
    pick(i, false);
    const for <M> in [1, 0] { need(M); }
}
