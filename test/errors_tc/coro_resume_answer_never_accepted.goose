// error: no yield of coro fn f accepts Ev.C: its yields accept A, B
// Where every yield of a coroutine lists the answers it takes, a resume
// passing a variant none of them lists is rejected where it is written (§7.16).
enum Ev { A, B, C }
coro fn f(n: i64) yield i64 resume Ev {
    let a = yield n as (A, B);
    match a { A => {}, B => {}, }
}
fn main() { var x = f { 1 }; resume(x, Ev.A); resume(x, Ev.C); }
