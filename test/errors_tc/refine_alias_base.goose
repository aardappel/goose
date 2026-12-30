// error: value 0 does not satisfy the refinement of type Month
// A value passing the derived predicate must still satisfy its base.
type Month = u8 where self >= 1 && self <= 12;
type SmallMonth = Month where self <= 6;
fn main() { let x: SmallMonth = 0; print(x, "\n"); }
