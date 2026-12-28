// error: s may alias parameter o, which the iterations of this par for write
// A global initializer calls go before a global slice is rebound. The
// same body runs again after the rebind (§§11.3, 12).
var b: i64[>..] = [1, 2, 3, 4];
var bytes: const u8[:] = "abcdabcdabcdabcdabcdabcdabcdabcd";
fn mix(s: const u8[:], o: i64[:]) {
    par for i in o.len { o[i] = s[(o.len - 1 - i) * 8]; }
}
fn go() -> i64 { mix(bytes, b[..]); b[0] }
let initial = go();

fn main() {
    bytes = bytes_of(b);
    print(initial, go());
}
