// error: is in a for loop over make(), which the loop evaluated once
// A for loop whose body yields walks its sequence where it lies: a value the
// loop made would have to be kept across the suspension (R8).
fn make() -> i64[4] { [1, 2, 3, 4] }
coro fn f(n: i64) yield i64 { for x in make() { yield x; } }
fn main() { var x = f { 1 }; resume(x); }
