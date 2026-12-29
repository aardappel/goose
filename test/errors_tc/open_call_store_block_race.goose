// error: this reads through a reference or slice loaded out of storage, into out, which the iterations of this par for write
// The callee pointed `a` at `out`, which the block's iterations write
// (§§7.5, 11.3).
struct A { s: i64[:] }

fn each<F: fn(i64)>(a: A&, x: i64[:]) { a.s = x; F(1); }

fn main() {
    var b:   i64[>..] = [3, 4, 5, 6];
    var out: i64[>..] = [1, 2, 3, 4];
    var a = A { b[..] };
    each(a, out[..]) {
        let o = out[..];
        par for i in 4 { o[i] = a.s[3 - i]; }
    };
    print(out);
}
