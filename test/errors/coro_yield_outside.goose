// error: yield suspends a coro fn, and this is not the body of one
// yield is a keyword only in a coro fn's body; elsewhere it is a name.
fn f(n: i64) { yield n; }
fn main() { f(1); }
