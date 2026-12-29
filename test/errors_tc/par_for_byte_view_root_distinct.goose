// error: parameter s of mix is distinct, but this call may hand it the storage of o too
// The `bytes_of` view in a root struct's field is no storage distinct from
// the array it views (§§7.1, 12).
root struct A { s: const u8[:] }

fn mix(s: distinct const u8[:], o: distinct i64[:]) {
    par for i in o.len { o[i] = s[(o.len - 1 - i) * 8]; }
}
fn f(a: const A&, o: i64[:]) { mix(a.s, o); }

fn main() {
    var b: i64[>..] = [1, 2, 3, 4];
    let a = A { bytes_of(b) };
    f(a, b[..]);
    print(b);
}
