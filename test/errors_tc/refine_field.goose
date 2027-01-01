// error: value 0 does not satisfy the refinement of type Month
type Month = u8 where self >= 1 && self <= 12;
struct S { m: Month }
fn main() { let s = S{ m: 0 }; print(s.m, "\n"); }
