// error: cannot call f: it shrinks b while a.name is still used
// Two root structs of one type hold a `bytes_of` view in different fields: the
// function checked for the first is checked again for the second (§§5.1, 12).
root struct A { name: const u8[:], raw: const u8[:] }

fn clear(s: const u8[:], b: i64[>..]&) {
    b.clear();
    b.push(9);
    print(s[0]);
}
fn f(a: const A&, b: i64[>..]&) { clear(a.name, b); }

fn main() {
    var b: i64[>..] = [1, 2, 3, 4];
    let z = A { "abc", bytes_of(b) };
    f(z, b);
    let a = A { bytes_of(b), "abc" };
    f(a, b);
}
