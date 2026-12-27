// error: ensures is followed by the condition every return establishes (§7.18)
fn f(n: i64) ensures { print(n); }
fn main() { f(1); }
