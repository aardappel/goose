// error: cannot call f: it shrinks b while a is still used
// A reference bound before a `bytes_of` view is stored in what it refers to
// leads to that view where it is passed on (§§5.1, 12).
struct A { s: const u8[:] }

fn clear(s: const u8[:], b: i64[>..]&) {
    b.clear();
    b.push(9);
    print(s[0]);
}
fn f(a: const A&, b: i64[>..]&) { clear(a.s, b); }

fn main() {
    var b: i64[>..] = [1, 2, 3, 4];
    var a = A { "abc" };
    let r: const A& = a;
    a.s = bytes_of(b);
    f(r, b);
}
