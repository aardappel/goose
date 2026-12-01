// error: what this return hands on is a view of
// Five handles claimed in the unwinding call saturate the handed-up view's
// mark past four answers, and the mark then names every handle: any claim
// the unwind runs refuses the return, the first one standing for the rest.
// Conservative where the mark lost which view r is bound as; the from-return
// hands to a caller above every claim that fires.
import slice_pool;
var pool = slice_pool<u8> {};
var src: u8[8] = ['a', 'b', 'c', 'd', 'e', 'f', 'g', 'h'];
fn probe() -> u8[:] {
    return tok(3) from probe;
}
fn tok(k: i64) -> u8[:] {
    let s1: own u8[:] = pool.take_slice(1);
    let s2: own u8[:] = pool.take_slice(1);
    let s3: own u8[:] = pool.take_slice(1);
    let s4: own u8[:] = pool.take_slice(1);
    let s5: own u8[:] = pool.take_slice(1);
    var r: u8[:] = src[..0];
    if k == 1 { r = s1[..]; } else if k == 2 { r = s2[..]; } else if k == 3 { r = s3[..]; } else if k == 4 { r = s4[..]; } else { r = s5[..]; }
    defer pool.release(s1);
    defer pool.release(s2);
    defer pool.release(s3);
    defer pool.release(s4);
    defer pool.release(s5);
    return r from probe;
}
fn main() { print(probe().len); }
