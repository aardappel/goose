// error: cannot clear b while v is still used
// A callee copies the `bytes_of` view in a root struct's field into another
// holder, which holds one from there on (§§5.1, 12).
root struct A { s: const u8[:] }

fn copy(d: A&, a: const A&) { d.s = a.s; }

fn main() {
    var b: i64[>..] = [1, 2, 3, 4];
    let a = A { bytes_of(b) };
    var d = A { "abc" };
    copy(d, a);
    let v = d.s;
    b.clear();
    b.push(9);
    print(v[0]);
}
