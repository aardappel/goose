// error: fn f in enum Op cannot be extern, export, thread_fn or simd
enum Op { Plus, Minus, extern fn f(o) -> i64 = "f"; }
fn main() {}
