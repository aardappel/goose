// error: cannot release h while w is still used
// The same captured binding as own_view_block_binding_ok.goose, with the
// use after the release the consume scan refuses (§5.5).
import slice_pool;
var pool = slice_pool<u8> {};
var src: u8[8] = ['a','b','c','d','e','f','g','h'];
fn pick<F: fn() -> i64>() -> i64 { return F(); }
fn main() {
    let h: own u8[:] = pool.take_slice(4);
    var w: u8[:] = h;
    let t = pick() { w = h[..2]; 0 };
    pool.release(h);
    print(w[..]);
}
