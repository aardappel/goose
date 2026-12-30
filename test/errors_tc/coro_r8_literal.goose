// error: this yield stands in a literal
// The fields before it are evaluated and would wait for the yield (R8).
struct P { x: i64, y: i64 }
coro fn f(n: i64) yield i64 resume i64 {
    let p = P { x: n, y: yield 1 };
    print(p.x);
}
fn main() { var x = f { 1 }; resume(x, 1); }
