// error: a function has one ensures clause: join its conditions with && (§7.18)
fn f(n: i64) -> r: i64 ensures r > 0 ensures r < 5 { 3 }
fn main() { print(f(1)); }
