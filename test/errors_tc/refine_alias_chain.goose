// error: value 13 does not satisfy the refinement of type SmallMonth
type Month = u8 where self >= 1 && self <= 12;
type SmallMonth = Month where self <= 6;
fn main() { let x: SmallMonth = 13; print(x, "\n"); }
