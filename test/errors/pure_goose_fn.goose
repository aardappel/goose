// error: pure is for extern fn declarations
// A Goose function's effects are inferred from its body (§7.10).
pure fn square(x: i64) -> i64 { x * x }
fn main() { print(square(3)); }
