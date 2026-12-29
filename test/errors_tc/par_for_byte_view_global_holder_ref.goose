// error: s may alias parameter o, which the iterations of this par for write
// A reference to a global holder leads to a `bytes_of` view that a function
// checked later stores there (§§11.3, 12).
struct View { bytes: const u8[:] }

var b: i64[>..] = [1, 2, 3, 4];
var shared = View { "abcdabcdabcdabcdabcdabcdabcdabcd" };

fn mix(s: const u8[:], o: i64[:]) {
    par for i in o.len { o[i] = s[(o.len - 1 - i) * 8]; }
}
fn f(v: const View&, o: i64[:]) { mix(v.bytes, o); }
fn go() {
    f(shared, b[..]);
    print(b);
}

fn main() {
    go();
    shared.bytes = bytes_of(b);
    go();
}
