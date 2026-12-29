// error: storing a reference rooted at inner, which does not outlive the destination
// The store is made by the inner of two calls around the block: both map it
// to `a` (§§7.5, 9.5).
struct A { s: i64[:] }

fn each<F: fn(i64)>(a: A&, x: i64[:]) { a.s = x; F(1); }

fn mid<F: fn(i64)>(q: A&, y: i64[:]) { each(q, y, F); }

fn main() {
    var b: i64[>..] = [3, 4, 5, 6];
    var kept = b[..];
    {
        var inner: i64[>..] = [1, 2, 3, 4];
        var a = A { b[..] };
        mid(a, inner[..]) { kept = a.s; };
    }
    print(kept);
}
