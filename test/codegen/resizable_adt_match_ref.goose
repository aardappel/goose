// runtime-debug: binding a resizable ADT payload by reference in a match arm
enum Value { A { items: i64[>..] } }
fn main() {
    var v: Value.. = Value.A { items: [1, 2, 3] };
    match v {
        A &a => print(a.items.len, " ", a.items[0])
    }
}
