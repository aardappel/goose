// error: what this return hands on is a view of
// Five handles claimed by defers saturate the returned view's mark past
// four answers: the mark then names every handle, so the claim of any of
// them refuses the return, as it does at four (§5.5).
import slice_pool;
var bytes = slice_pool<u8> {};
var src: u8[8] = ['a', 'b', 'c', 'd', 'e', 'f', 'g', 'h'];
fn peak(k: i64) -> u8[:] {
    let s1 = bytes.take_slice(8);
    let s2 = bytes.take_slice(8);
    let s3 = bytes.take_slice(8);
    let s4 = bytes.take_slice(8);
    let s5 = bytes.take_slice(8);
    var r: u8[:] = src[..0];
    if k == 1 { r = s1[..]; } else if k == 2 { r = s2[..]; } else if k == 3 { r = s3[..]; } else if k == 4 { r = s4[..]; } else { r = s5[..]; }
    defer bytes.release(s1);
    defer bytes.release(s2);
    defer bytes.release(s3);
    defer bytes.release(s4);
    defer bytes.release(s5);
    return r;
}
fn main() { print(peak(1)[..]); }
