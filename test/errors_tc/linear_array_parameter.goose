// error: an array of linear-holding elements (Slot[>..<]) is not passed by value
struct Buf { n: i64 }
struct Slot { b: linear Buf? }
fn eat(xs: Slot[>..<]) {}
fn main() {}
