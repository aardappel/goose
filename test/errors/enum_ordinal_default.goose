// error: constant ordinal of enum S has a default: a variant that leaves its ordinal off takes the next free one
// A variant without an ordinal takes the next free one, never a default.
enum S(ordinal: u8 = 3) { A, B }
fn main() {}
