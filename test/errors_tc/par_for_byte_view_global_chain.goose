// error: s may alias parameter o, which the iterations of this par for write
// The functions are checked in the opposite order to the stores that pass
// a byte view from src through middle to dst (§§11.3, 12).
struct View { bytes: const u8[:] }
var b: i64[>..] = [1, 2, 3, 4];
var dst = View { "abcdabcdabcdabcdabcdabcdabcdabcd" };
var middle = dst;
var src = dst;

fn mix(s: const u8[:], o: i64[:]) {
    par for i in o.len { o[i] = s[(o.len - 1 - i) * 8]; }
}
fn go() { mix(dst.bytes, b[..]); }
fn apply() { dst = middle; }
fn copy() { middle = src; }
fn put(v: View&, s: const u8[:]) { v.bytes = s; }

fn main() {
    go();
    apply();
    copy();
    put(src, bytes_of(b));
    copy();
    apply();
    go();
    print(b);
}
