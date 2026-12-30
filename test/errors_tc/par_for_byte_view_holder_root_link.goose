// error: s may alias parameter o, which the iterations of this par for write
// The byte view in a root struct is reached through a holder's reference
// when that holder is passed by value (§§11.3, 12).
root struct View { bytes: const u8[:] }
struct Link { v: const View& }

fn mix(s: const u8[:], o: i64[:]) {
    par for i in o.len { o[i] = s[(o.len - 1 - i) * 8]; }
}
fn f(l: Link, o: i64[:]) { mix(l.v.bytes, o); }

fn main() {
    var b: i64[>..] = [1, 2, 3, 4];
    let v = View { b.bytes_of() };
    f(Link { v }, b[..]);
    print(b);
}
