// error: generic enum Opt cannot declare functions yet
enum Opt<T> { None, Some { v: T, fn get(o) -> T { o.v } } }
fn main() {}
