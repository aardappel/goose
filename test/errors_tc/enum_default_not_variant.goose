// error: argument 1: i64 is not a variant of Op, whose default case this is
// A default case in an enum takes that enum's variants and nothing else.
enum Op { Plus, Minus, fn f(o) -> i64 { 1 } }
fn main() { print(f(5)); }
