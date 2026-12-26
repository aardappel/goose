// error: requires is followed by the condition every call meets (§7.17)
fn f(n: i64) requires { print(n); }
fn main() { f(1); }
