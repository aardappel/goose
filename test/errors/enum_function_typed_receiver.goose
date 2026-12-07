// error: fn f in variant Op.Plus takes its first parameter, o, untyped: it is the variant
enum Op { Plus { fn f(o: Op.Plus) -> i64 { 1 } }, Minus }
fn main() {}
