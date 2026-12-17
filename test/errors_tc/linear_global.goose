// error: a global of type linear u64 would hold its obligation for good
trusted fn make() -> linear u64 { 21 }
let bad = make();
fn main() { print(bad); }
