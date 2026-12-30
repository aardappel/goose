// error: value 1.5 does not satisfy the refinement of type Ratio
type Ratio = f64 where self >= 0.0 && self <= 1.0;
fn main() { let r: Ratio = 1.5; print(r, "\n"); }
