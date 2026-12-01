// A fresh own run handed up through a from-return takes its obligation with
// it: the unwind crosses no claim that would free it, and the target's
// caller moves and consumes it as the producer's own value (§5.5).
import slice_pool;
var pool = slice_pool<u8> {};
fn tok() -> own u8[:] {
    return pool.take_slice(2) from probe;
}
fn probe() -> own u8[:] {
    return tok() from probe;
}
fn main() {
    let t = probe();
    print(t.len);
    pool.release(t);
}
