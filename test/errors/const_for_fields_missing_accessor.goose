// error: fields requires two or three bindings
struct S { a: i64 }
fn main() { const for <N> in fields<S> {} }
