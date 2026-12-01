// error: cannot release s while r is still used
// The use defer is written first, the release defer after it, so at every
// exit of the block the release body runs before the use body (§6.6): the
// view still names what the release gives back. The discharge of the claim
// reads the earlier body's use at every exit of the releases' block.
import slice_pool;
var bytes = slice_pool<u8> {};
fn go() {
    let s = bytes.take_slice(8);
    let r: u8[:] = s;
    defer print(r[..]);      // written first: its body runs last at the exit
    defer bytes.release(s);  // written last: releases before the use
}
fn main() { go(); }
