// error: this call can only fail: need requires `k > 0` (here `N > 0`)
// The specialization for N == 1 would meet the clause, but never runs.
fn need(k: i64) requires k > 0 { print(k); }
fn use<i64 N>(xs: i64[N]&) { need(N); }
fn main() {
    let none: i64[0] = [];
    let one: i64[1] = [0];
    if false { use(one); }
    use(none);
}
