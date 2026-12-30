// error: cannot clear b while v is still used
// A block binds a variable of its own function to the `bytes_of` view its
// caller read out of a root struct's field (§§5.1, 12).
root struct A { s: const u8[:] }

fn each<F: fn(const u8[:])>(a: const A&) { F(a.s); }

fn main() {
    var b:    i64[>..] = [1, 2, 3, 4];
    var text: u8[>..]  = "abc";
    let a = A { bytes_of(b) };
    var v: const u8[:] = text[..];
    each(a) { x => v = x; };
    b.clear();
    b.push(9);
    print(v[0]);
}
