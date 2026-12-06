// error: an array of fixed length cannot hold linear values (linear Buf?)
// Linear values enter and leave an array one at a time, by push and pop.
struct Buf { n: i64 }
struct Table { slots: (linear Buf?)[4] }
fn main() {}
