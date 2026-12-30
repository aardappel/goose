// error: cannot clear b while r is still used
// A reference to a root struct leads to the `bytes_of` view in its field, also
// where that is stored after the reference is bound (§§5.1, 12).
root struct A { s: const u8[:] }

fn main() {
    var b: i64[>..] = [1, 2, 3, 4];
    var a = A { "abc" };
    let r: const A& = a;
    a.s = bytes_of(b);
    b.clear();
    b.push(9);
    print(r.s[0]);
}
