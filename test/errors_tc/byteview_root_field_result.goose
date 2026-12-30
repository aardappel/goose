// error: cannot clear b while v is still used
// A `bytes_of` view returned out of a root struct's field views the array it
// was made of (§§5.1, 12).
root struct A { s: const u8[:] }

fn gets(a: const A&) -> const u8[:] { return a.s; }

fn main() {
    var b: i64[>..] = [1, 2, 3, 4];
    let a = A { bytes_of(b) };
    let v = gets(a);
    b.clear();
    b.push(9);
    print(v[0]);
}
