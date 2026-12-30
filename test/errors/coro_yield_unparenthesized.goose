// error: a yield inside a larger expression is written in parentheses
// A yield takes the whole expression after it as its value, so inside
// another expression it is written in parentheses.
coro fn f(n: i64) yield i64 resume i64 { let a = 1 + yield n; }
fn main() { }
