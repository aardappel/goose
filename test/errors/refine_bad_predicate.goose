// error: refinement predicates support only `self`, literals
let lower = 1;
type Month = u8 where self >= lower;
fn main() {}
