// error: storing a reference rooted at inner, which does not outlive the destination
// The two calls pass the same holders in the other order, so only the second
// stores into the one `look` reads (§§7.5, 9.5).
struct A { s: i64[:] }

fn two<F: fn(i64)>(a: A&, c: A&, x: i64[:]) { a.s = x; F(1); }

fn main() {
    var b: i64[>..] = [3, 4, 5, 6];
    var kept = b[..];
    {
        var inner: i64[>..] = [1, 2, 3, 4];
        var a = A { b[..] };
        var a2 = A { b[..] };
        fn look(i: i64) { kept = a.s; }
        two(a2, a, inner[..], look);
        two(a, a2, inner[..], look);
    }
    print(kept);
}
