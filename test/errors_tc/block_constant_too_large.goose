// error: constant 300 does not fit u8
// A block's constant adapts to the u8 that narrow returns (§7.6).
fn narrow<F>() -> u8 { F() }
fn main() { print(narrow() { 300 }); }
