// error: cannot consume s while t is still used
// The view of a handle's run returns through a borrowing call: whatever
// reads it in tail's body does not end the track, and the release while t
// is used is a consume of a view still read (§5.5).
import slice_pool;
var pool = slice_pool<u8> {};
fn tail(s: u8[:]) -> u8[:] { return s[1..]; }
fn main() {
    let s: own u8[:] = pool.take_slice(3);
    let t = tail(s);
    pool.release(s);
    print(t);
}
