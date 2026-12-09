// error: an array of linear-holding elements (Slot[>..<]) is not returned by value
// One is the variable declaring it for its whole life.
struct Buf { n: i64 }
struct Slot { b: linear Buf? }
fn make() -> Slot[>..<] { [] }
fn main() {}
