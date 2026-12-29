// error: storing a reference rooted at inner, which does not outlive the destination
// The callee stores what a holder passed by value holds: the block reads
// that out of `a` (§§7.5, 9.5).
struct A { s: i64[:] }

fn each<F: fn(i64)>(a: A&, x: A) { a.s = x.s; F(1); }

fn main() {
    var b: i64[>..] = [3, 4, 5, 6];
    var kept = b[..];
    {
        var inner: i64[>..] = [1, 2, 3, 4];
        var a = A { b[..] };
        each(a, A { inner[..] }) { kept = a.s; };
    }
    print(kept);
}
