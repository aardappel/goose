// error: s may alias parameter o, which the iterations of this par for write
// A `bytes_of` view returned out of a root struct's field may view the array
// the iterations write, whose elements are of another type (§§11.3, 12).
root struct A { s: const u8[:] }

fn gets(a: const A&) -> const u8[:] { return a.s; }
fn mix(s: const u8[:], o: i64[:]) {
    par for i in o.len { o[i] = s[(o.len - 1 - i) * 8]; }
}

fn main() {
    var b: i64[>..] = [1, 2, 3, 4];
    let a = A { bytes_of(b) };
    mix(gets(a), b[..]);
    print(b);
}
