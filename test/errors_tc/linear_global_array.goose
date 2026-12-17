// error: an array of fixed length cannot hold linear values (linear u64)
trusted fn make() -> linear u64 { 21 }
let bad = [make(), make()];
fn main() { print(bad.len); }
