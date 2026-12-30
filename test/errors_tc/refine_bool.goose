// error: value false does not satisfy the refinement of type Flag
type Flag = bool where self;
fn main() { let f: Flag = !true; print(f, "\n"); }
