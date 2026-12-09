// error: field b of variant Slot.Full holds a linear value (linear Buf?): an enum's payloads cannot hold linear values
// A match binds a payload by value and an assignment replaces a variant,
// either of which would copy or drop what the payload holds.
struct Buf { n: i64 }
enum Slot { Full { b: linear Buf? }, Empty }
fn main() {}
