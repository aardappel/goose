// error: refinement type Grid must be based on a scalar type
type Grid = u8[4] where self[0] >= 1;
fn main() {}
