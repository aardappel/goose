// error: cannot consume s1 while r is still used
// Views bound from branches as one value: the join's value may be either's
// view, so the release judges r as it judges a view bound in one branch
// (§5.5).
import slice_pool;
var pool = slice_pool<u8> {};
var src: u8[4] = ['a', 'b', 'c', 'd'];
fn go(c: bool) {
    let s1: own u8[:] = pool.take_slice(1);
    let r = if c { s1[..] } else { src[..] };
    pool.release(s1);
    print(r);
}
fn main() { go(true); }
