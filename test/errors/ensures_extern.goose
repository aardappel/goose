// error: extern fn cannot have an ensures clause: it has no body to prove it in (§7.18)
extern fn c_half(n: i64) -> r: i64 ensures r >= 0;
fn main() { print(c_half(4)); }
