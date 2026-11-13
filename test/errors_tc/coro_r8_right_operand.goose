// error: this yield stands in the right operand of an operator
// The left operand is evaluated first and would wait for the yield (R8); a
// yield as the left operand is fine.
coro fn f(n: i64) yield i64 resume i64 {
    let s = n + (yield n);
    print(s);
}
fn main() { var x = f { 1 }; resume(x, 0); }
