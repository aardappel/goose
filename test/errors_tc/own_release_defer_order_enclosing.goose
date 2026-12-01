// error: cannot release s while r is still used
// The release defer's claim discharges at its own block's exit, which comes
// before the enclosing block's, where the use defer's body runs: the use of
// the enclosing block is after the release whatever the written order.
import slice_pool;
var bytes = slice_pool<u8> {};
fn go() {
    let s = bytes.take_slice(8);
    let r: u8[:] = s;
    defer print("outer use ", r[..]);  // its body runs at the enclosing block's exits
    {
        defer bytes.release(s);        // its claim discharges at this block's exit
    }
}
fn main() { go(); }
