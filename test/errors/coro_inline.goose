// error: coro fn cannot be inline: what a resume runs is its body already
inline coro fn f(n: i64) yield i64 { yield n; }
fn main() {}
