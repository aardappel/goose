// error: cannot copy the payload of A by value: it is resizable; bind it by reference (&a)
// By-value binding of a resizable ADT payload is not supported; use &-binder.
enum Value { A { items: i64[>..] } }
fn main() { var v: Value.. = Value.A { items: [1, 2] }; match v { A a => print(a.items.len) } }
