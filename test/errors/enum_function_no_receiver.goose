// error: fn f in enum Op takes the value it is called on as its first parameter
enum Op { Plus, Minus, fn f() -> i64 { 1 } }
fn main() {}
