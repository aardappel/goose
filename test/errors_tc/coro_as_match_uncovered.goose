// error: match does not cover variant Ev.B
// A match over a yield covers the answers the yield lists, all of them.
enum Ev { A, B, C }
coro fn f(n: i64) yield i64 resume Ev {
    match yield n as (A, B) { A => {}, }
}
fn main() { var x = f { 1 }; resume(x, Ev.A); }
