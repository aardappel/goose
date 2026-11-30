// A view of a handle's run read out of a borrowing call is used, and only
// then does the handle's consume come: no error. The return hands the run's
// length, which nothing freed.
import slice_pool;
var pool = slice_pool<u8> {};
fn tail(s: u8[:]) -> u8[:] { return s[1..]; }
fn main() {
    let s: own u8[:] = pool.take_slice(3);
    print(tail(s).len);
    pool.release(s);
}
