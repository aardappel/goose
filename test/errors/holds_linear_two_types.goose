// error: holds_linear takes exactly one type
fn f<T>() { const assert !holds_linear<T, T>, "plain"; }
fn main() { f<i64>(); }
