// error: is not fixed-size: a coroutine's frame holds its parameters
// A frame is a fixed-size value, so its parameters are: an array that grows
// is taken by reference (4.1).
coro fn f(xs: i64[>..]) yield i64 { yield 1; }
fn main() { }
