// error: extern fn clock_ns is not declared pure
import os;
fn main() {
    var ts: i64[>..] = [0, 0, 0, 0];
    par for &t in ts { t = clock_ns(); }
    print(ts.len);
}
