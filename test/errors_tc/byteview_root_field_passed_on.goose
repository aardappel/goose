// error: cannot call f: it shrinks b while a.s is still used
// A callee passes the `bytes_of` view in a root struct's field on beside the
// array it views, which the next callee shrinks (§§5.1, 12).
root struct A { s: const u8[:] }

fn clear(s: const u8[:], b: i64[>..]&) {
    b.clear();
    b.push(9);
    print(s[0]);
}
fn f(a: const A&, b: i64[>..]&) { clear(a.s, b); }

fn main() {
    var b: i64[>..] = [1, 2, 3, 4];
    let a = A { bytes_of(b) };
    f(a, b);
}
