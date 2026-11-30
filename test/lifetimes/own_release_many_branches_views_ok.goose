// The same five handles bound along five paths as
// own_release_many_branches_views.goose, with no view kept past the last
// one's consume: the saturated mark names every handle, and each release
// still just checks that r has met its last use, which it has.
import slice_pool;
var bytes = slice_pool<u8> {};
var src: u8[4] = ['a', 'b', 'c', 'd'];
fn go(k: i64) -> i64 {
    let s1 = bytes.take_slice(1);
    let s2 = bytes.take_slice(1);
    let s3 = bytes.take_slice(1);
    let s4 = bytes.take_slice(1);
    let s5 = bytes.take_slice(1);
    var r: u8[:] = src[..0];
    if k == 1 { r = s1; } else if k == 2 { r = s2; } else if k == 3 { r = s3; } else if k == 4 { r = s4; } else { r = s5; }
    let n = r.len;
    bytes.release(s1);
    bytes.release(s2);
    bytes.release(s3);
    bytes.release(s4);
    bytes.release(s5);
    return n;
}
fn main() { print(go(1)); }
