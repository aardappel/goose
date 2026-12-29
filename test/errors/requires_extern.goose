// error: extern fn cannot have a requires clause: it has no body to check it in (§7.17)
extern fn c_half(n: i64) -> i64 requires n > 0;
fn main() { print(c_half(4)); }
