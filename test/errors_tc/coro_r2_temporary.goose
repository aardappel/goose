// error: yields while the non-fixed-size temporary str(n)
// A temporary lives to the end of its statement, on a data stack a suspended
// coroutine does not keep (R2).
coro fn f(n: i64) yield i64 {
    if str(n).len > 0 { yield n; }
}
fn main() { var x = f { 1 }; resume(x); }
