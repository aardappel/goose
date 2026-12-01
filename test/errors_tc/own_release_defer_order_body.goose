// error: cannot release s while the body of the defer
// The later-running body reads the handle itself and takes the view it wants
// there: the release body before it has given the run back (§5.5, §6.6).
import slice_pool;
var bytes = slice_pool<u8> {};
fn go() {
    let s = bytes.take_slice(8);
    defer { let r: u8[:] = s; print("use ", r[..]); }  // runs after the release at the exit
    defer bytes.release(s);                            // runs first
}
fn main() { go(); }
