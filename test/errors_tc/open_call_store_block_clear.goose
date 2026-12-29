// error: cannot clear out while a is still used: a reference into it was stored there
// The callee's store has `a` hold a slice of `out` while the block shrinks
// it (§§5.1, 7.5).
struct A { s: i64[:] }

fn each<F: fn(i64)>(a: A&, x: i64[:]) { a.s = x; F(1); }

fn main() {
    var b:   i64[>..] = [3, 4, 5, 6];
    var out: i64[>..] = [1, 2, 3, 4];
    var a = A { b[..] };
    each(a, out[..]) {
        out.clear();
        out.push(77);
        print(a.s[0]);
    };
}
