// error: storing a reference rooted at inner, which does not outlive the destination
// The block runs while `each` is still being checked, after its store: what
// `a` holds there is what `each` put in it (§§7.5, 9.5).
struct A { s: i64[:] }

fn each<F: fn(i64)>(a: A&, x: i64[:]) { a.s = x; F(1); }

fn main() {
    var b: i64[>..] = [3, 4, 5, 6];
    var kept = b[..];
    {
        var inner: i64[>..] = [1, 2, 3, 4];
        var a = A { b[..] };
        each(a, inner[..]) { kept = a.s; };
    }
    print(kept);
}
