// error: storing a reference rooted at inner, which does not outlive the destination
// The first call stores into `a2` and leaves `a`, which `look` reads, alone;
// the second is the same specialization storing into `a`, so `look` is
// checked again for it (§§7.5, 9.5).
struct A { s: i64[:] }

fn each<F: fn(i64)>(a: A&, x: i64[:]) { a.s = x; F(1); }

fn main() {
    var b: i64[>..] = [3, 4, 5, 6];
    var kept = b[..];
    {
        var inner: i64[>..] = [1, 2, 3, 4];
        var a = A { b[..] };
        var a2 = A { b[..] };
        fn look(i: i64) { kept = a.s; }
        each(a2, inner[..], look);
        each(a, inner[..], look);
    }
    print(kept);
}
