// error: cannot clear b while v is still used
// The view of `b`'s bytes the callee stored is one in the block as well,
// whatever its element type (§§5.1, 7.5).
struct A { s: const u8[:] }

fn each<F: fn(i64)>(a: A&, x: const u8[:]) { a.s = x; F(1); }

fn main() {
    var b: i64[>..] = [3, 4, 5, 6];
    var u: u8[>..]  = "hello";
    var a = A { u[..] };
    each(a, bytes_of(b)) {
        let v = a.s;
        b.clear();
        b.push(9);
        print(v[0]);
    };
}
