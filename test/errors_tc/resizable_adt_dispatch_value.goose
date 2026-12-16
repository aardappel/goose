// error: cannot copy the payload of A by value into a case of size: it is resizable; take it by reference
// By-value dispatch of a resizable ADT payload is not supported.
enum Value { A { items: i64[>..] } }
fn size(a: Value.A) -> i64 { a.items.len }
fn main() { var v: Value.. = Value.A { items: [1, 2] }; print(size(v)); }
