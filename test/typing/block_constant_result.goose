// xfail: stdout-O1,O2 -5
// The block's constant adapts to the u8 that narrow returns (§7.6), and ~4 is
// 251 as a u8 (§6.1).
fn narrow<F>() -> u8 { F() }
fn main() { print(narrow() { ~4 }); }
