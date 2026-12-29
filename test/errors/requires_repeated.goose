// error: a function has one requires clause: join its conditions with && (§7.17)
fn f(n: i64) requires n > 0 requires n < 5 { print(n); }
fn main() { f(1); }
