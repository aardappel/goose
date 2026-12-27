// error: cannot call f: it shrinks b while c.s is still used
// A `bytes_of` view stored through one parameter may be read back through
// another, which some call hands the same storage (§§5.1, 12).
root struct A { s: const u8[:] }

fn clear(s: const u8[:], b: i64[>..]&) {
    b.clear();
    b.push(9);
    print(s[0]);
}
fn f(a: A&, c: const A&, b: i64[>..]&) {
    a.s = bytes_of(b);
    clear(c.s, b);
}
fn pick(x: const A&, y: const A&, n: i64) -> const A& {
    if n > 0 { return x; }
    return y;
}

fn main() {
    var b: i64[>..] = [1, 2, 3, 4];
    var a = A { "abc" };
    let z = A { "xyz" };
    f(a, pick(a, z, b.len), b);
}
