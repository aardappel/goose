// error: a block cannot yield in this implementation
// A block passed to a function is inlined into the coroutine's body, but the
// function's own variables are not the frame's: this implementation leaves
// yielding blocks out (coroutines.md 4.6).
fn twice<F>() { F(); F(); }
coro fn f(n: i64) yield i64 {
    twice() { yield n; };
}
fn main() { var x = f { 1 }; resume(x); }
