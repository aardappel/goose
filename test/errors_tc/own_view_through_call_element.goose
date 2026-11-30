// error: cannot consume s while e is still used
// An element reference returns through a borrowing call and is kept in a
// reference variable: it points into the handle's run, so the release while
// it is used is a consume of a view still read (§5.5). A binding without a
// type copies the byte and is no view; the reference annotation keeps one.
import slice_pool;
var pool = slice_pool<u8> {};
fn head(s: u8[:]) -> const u8& { return s[0]; }
fn main() {
    let s: own u8[:] = pool.take_slice(3);
    let e: const u8& = head(s);
    pool.release(s);
    print(e);
}
