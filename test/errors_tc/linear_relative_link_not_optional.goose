// error: a linear value with no empty state
// A linear link is read with take(), which leaves it null: it is declared optional.
struct Node { v: i64, next: linear Node&<u32> }
fn main() {}
