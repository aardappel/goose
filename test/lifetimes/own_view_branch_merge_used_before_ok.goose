// The merged value of a branch may be either branch's view; used before the
// handle's consume, as any view is, and the consume after its last use
// judges the variable as it judges one bound in a branch (§5.5).
import slice_pool;
var pool = slice_pool<u8> {};
var src: u8[4] = ['a', 'b', 'c', 'd'];
fn go(c: bool) {
    let s1: own u8[:] = pool.take_slice(1);
    let r = if c { s1[..] } else { src[..] };
    print(r.len);
    pool.release(s1);
}
fn main() {
    go(true);
    go(false);
}
