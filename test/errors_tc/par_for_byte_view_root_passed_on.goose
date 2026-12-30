// error: s may alias parameter o, which the iterations of this par for write
// A callee passes the `bytes_of` view in a root struct's field on beside the
// array it views, whose elements the iterations write (§§11.3, 12).
root struct A { s: const u8[:] }

fn mix(s: const u8[:], o: i64[:]) {
    par for i in o.len { o[i] = s[(o.len - 1 - i) * 8]; }
}
fn f(a: const A&, o: i64[:]) { mix(a.s, o); }

fn main() {
    var b: i64[>..] = [1, 2, 3, 4];
    let a = A { bytes_of(b) };
    f(a, b[..]);
    print(b);
}
