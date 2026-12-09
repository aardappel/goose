// error: field b of struct Holder has type linear Buf&, a linear value with no empty state
// A linear field is read with take(), which leaves it empty, so its type needs
// an empty value: an optional reference or a slice.
struct Buf { n: i64 }
struct Holder { b: linear Buf& }
fn main() {}
