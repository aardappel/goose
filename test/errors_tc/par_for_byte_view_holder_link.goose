// error: s may alias parameter o, which the iterations of this par for write
// A holder passed by value leads to the byte view stored in its referent
// after the holder was made (§§11.3, 12).
struct View { bytes: const u8[:] }
struct Link { v: const View& }

fn mix(s: const u8[:], o: i64[:]) {
    par for i in o.len { o[i] = s[(o.len - 1 - i) * 8]; }
}
fn f(l: Link, o: i64[:]) { mix(l.v.bytes, o); }

fn main() {
    var b: i64[>..] = [1, 2, 3, 4];
    var v = View { "abc" };
    let l = Link { v };
    v.bytes = ::bytes_of(b);
    f(l, b[..]);
    print(b);
}
