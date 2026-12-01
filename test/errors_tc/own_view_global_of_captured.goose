// error: storing a view read from own handle h
// A global holds no stored views: it outlives every consume, which no scan
// of a block's caller judges (§5.5).
import slice_pool;
var pool = slice_pool<u8> {};
var src: u8[8] = ['a','b','c','d','e','f','g','h'];
var g: u8[:] = src[..0];
fn pick<F: fn() -> i64>() -> i64 { return F(); }
fn main() {
    let h: own u8[:] = pool.take_slice(4);
    let t = pick() { g = h[..2]; 0 };
}
