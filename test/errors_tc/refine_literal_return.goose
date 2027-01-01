// error: value 13 does not satisfy the refinement of type Month
type Month = u8 where self >= 1 && self <= 12;
fn ret() -> Month { return 13; }
fn main() { print(ret(), "\n"); }
