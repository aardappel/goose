// error: this yield stands in an argument of a call
// What a statement has evaluated is not kept across a suspension (R8): an
// earlier argument would wait for the yield.
fn add(a: i64, b: i64) -> i64 { a + b }
coro fn f(n: i64) yield i64 resume i64 {
    let s = add(n, yield n);
    print(s);
}
fn main() { var x = f { 1 }; resume(x, 0); }
