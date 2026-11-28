// error: fields requires 2 or 3 binding(s)
struct S { a: i64 }
fn main() { const for <N, A, U, V> in fields<S> {} }
