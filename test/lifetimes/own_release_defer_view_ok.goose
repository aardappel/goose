// Views used by defer bodies live by the exits' order (§6.6): the release
// defer written first runs last, so a body written after it uses the view
// before the release, which is sound. A body of a defer written before a
// release defer, which the exit runs after it, is the error of
// test/errors_tc/own_release_defer_order.goose.
import slice_pool;
var bytes = slice_pool<u8> {};

fn takeit(x: u8[:]) { print("took ", x.len); }

fn main() {
    let s = bytes.take_slice(4);
    let r: u8[:] = s;
    defer bytes.release(s);  // written first: its body runs last at the exit
    defer takeit(r);         // runs before the release: the view is still good
}
