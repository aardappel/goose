// error: s may alias parameter o, which the iterations of this par for write
// A holder copied out of a global may hold a `bytes_of` view that a function
// checked later stores there (§§11.3, 12).
struct View { bytes: const u8[:] }

var b: i64[>..] = [1, 2, 3, 4];
var shared = View { "abcdabcdabcdabcdabcdabcdabcdabcd" };

fn mix(s: const u8[:], o: i64[:]) {
    par for i in o.len { o[i] = s[(o.len - 1 - i) * 8]; }
}
fn go() {
    let v = shared;
    mix(v.bytes, b[..]);
    print(b);
}

fn main() {
    go();
    shared.bytes = bytes_of(b);
    go();
}
