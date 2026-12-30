// error: value 0 does not satisfy the refinement of type Month
type Month = u8 where self >= 1 && self <= 12;
fn takes(m: Month) -> u8 { return m; }
fn main() { let x = takes(0); print(x, "\n"); }
