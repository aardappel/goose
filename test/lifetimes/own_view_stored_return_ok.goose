// A slice read out of storage the borrowed argument names points where that
// storage's own value points, which the handle's consume does not free: the
// returned view outlives the release as any stored slice does (§5.5).
import slice_pool;
var pool = slice_pool<u8> {};
var src: u8[8] = ['a', 'b', 'c', 'd', 'e', 'f', 'g', 'h'];
fn stashed(args: u8[:][3]&) -> u8[:] { return args[0]; }
fn main() {
    var box: u8[:][3] = [src[..1], src[..2], src[..3]];
    let h: own u8[:] = pool.take_slice(4);
    let r = stashed(box);
    pool.release(h);
    print(r.len);
}
