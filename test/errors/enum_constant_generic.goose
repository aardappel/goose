// error: generic enum P cannot declare constants yet
enum P<T>(a: i64) { X(1) { v: T }, }
fn main() {}
