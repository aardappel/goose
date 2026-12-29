// error: parameter n of unused is distinct, but its type holds no reference or slice
// A concrete signature can be checked even when there is no Goose caller (§7.1).
export fn unused(n: distinct i64) -> i64 { n }
fn main() {}
