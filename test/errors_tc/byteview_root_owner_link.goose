// error: cannot call f: it shrinks b while A.s reached through x.a is still used
// A root struct that links to another leads to the `bytes_of` view in that
// one's field (§§5.1, 12).
root struct A { s: const u8[:] }
root struct Link { a: const A& }

fn clear(s: const u8[:], b: i64[>..]&) {
    b.clear();
    b.push(9);
    print(s[0]);
}
fn f(x: const Link&, b: i64[>..]&) { clear(x.a.s, b); }

fn main() {
    var b: i64[>..] = [1, 2, 3, 4];
    let a = A { bytes_of(b) };
    let x = Link { a };
    f(x, b);
}
