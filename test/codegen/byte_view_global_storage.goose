// A byte view escapes into one field of a global. Another global and the
// other field of the same root still hold strings (§§11.3, 12).
import std;
struct View { bytes: const u8[:] }
root struct Views { plain: View, raw: View }
var source = View { "abcdefgh" };
let strings = source;
var both = Views { View { "ABCDEFGH" }, View { "" } };
var b: i64[>..] = [1, 2, 3, 4];

fn put(v: View&, s: const u8[:]) { v.bytes = s; }
fn mix(s: const u8[:], o: i64[:]) {
    par for i in o.len { o[i] = s[o.len - 1 - i]; }
}
fn go() {
    let v = strings;
    mix(v.bytes, b[..]);
    print(b);
    mix(both.plain.bytes, b[..]);
    print(b);
}

fn main() {
    go();
    put(source, b.bytes_of());
    put(both.raw, b.bytes_of());
    go();
    print(both.raw.bytes.len);
}
