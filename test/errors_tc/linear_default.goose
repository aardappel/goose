// error: default<linear u64>() does not exist: linear u64 is a linear value with no empty state
// Only what produces a linear value makes one.
fn main() { let h = default<linear u64>(); }
