// error: storing a view read from own handle h
// A field of a captured holder is storage of its own, which the variable's
// consume scan does not walk: a view of a handle is never stored there
// (§5.5).
import slice_pool;
import slot_pool;
var pool = slice_pool<u8> {};
var src: u8[8] = ['a','b','c','d','e','f','g','h'];
struct Conn { v: u8[:] }
var conns = slot_pool<Conn> {};
fn pick<F: fn() -> i64>() -> i64 { return F(); }
fn main() {
    let h: own u8[:] = pool.take_slice(4);
    let c: own Conn& = conns.take(Conn { v: src[..0] });
    let t = pick() { c.v = h[..2]; 0 };
    conns.release(c) { };
}
