// error: what this return hands on is a view of h
// The from-return written below the target unwinds the call between, whose
// epilogue runs the defers that claimed h: the view handed to the target's
// caller reads stale bytes there (§5.5). The claim is judged for a
// long-distance return as it is judged for a local one.
import slice_pool;
var pool = slice_pool<u8> {};
fn probe() -> u8[:] {
    return tok() from probe;
}
fn tok() -> u8[:] {
    let h: own u8[:] = pool.take_slice(4);
    defer pool.release(h);
    return h[..] from probe;
}
fn main() { print(probe().len); }
