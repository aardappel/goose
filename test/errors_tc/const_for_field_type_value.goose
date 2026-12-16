// error: const for binding U is not a value
struct S { a: i64 }
fn main() { const for <N, A, U> in fields<S> { print(U); } }
