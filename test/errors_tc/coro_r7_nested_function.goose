// error: yield outside the body of a coro fn: fn helper cannot suspend
// Only the coroutine's own body yields (R7): a function nested in it is a
// function, which runs to its end.
coro fn f(n: i64) yield i64 {
    fn helper() { yield 3; }
    helper();
}
fn main() { var x = f { 1 }; resume(x); }
