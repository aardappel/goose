// error: fields requires two or three bindings
struct S { a: i64 }
fn main() { const for <N, A, U, I> in fields<S> {} }
