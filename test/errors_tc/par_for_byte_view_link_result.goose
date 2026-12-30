// error: s may alias parameter o, which the iterations of this par for write
// A recursive call returns a reference bounded by its argument. A link
// holding that result leads to the byte view too (§§7.8, 11.3, 12).
struct View { bytes: const u8[:] }
struct Link { v: const View& }

recursive fn get(l: const Link&, n: i64) -> const View& {
    if n > 0 { return get(l, n - 1); }
    return l.v;
}
fn mix(s: const u8[:], o: i64[:]) {
    par for i in o.len { o[i] = s[(o.len - 1 - i) * 8]; }
}
fn f(l: const Link&, o: i64[:]) { mix(l.v.bytes, o); }

fn main() {
    var b: i64[>..] = [1, 2, 3, 4];
    var v = View { "abc" };
    let l = Link { v };
    let other = Link { get(l, 1) };
    v.bytes = bytes_of(b);
    f(other, b[..]);
    print(b);
}
