// error: cannot sink h while r is still used
// A consuming call names itself: the view of the handle the argument's
// consume frees or hands on is still used (§5.5).
import slice_pool;
var pool = slice_pool<u8> {};
fn sink(x: own u8[:]) {}
fn main() {
    let h: own u8[:] = pool.take_slice(4);
    let r: u8[:] = h[..];
    sink(h);
    print(r[..]);
}
