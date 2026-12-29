// error: storing a reference rooted at inner, which does not outlive the destination
// Each level's block reads what the level above it stored (§§7.5, 7.8, 9.5).
struct A { s: i64[:] }

recursive fn each<F: fn(i64)>(n: i64, a: A&, x: i64[:]) {
    F(n);
    a.s = x;
    if n > 0 { each(n - 1, a, x, F); }
}

fn main() {
    var b: i64[>..] = [3, 4, 5, 6];
    var kept = b[..];
    {
        var inner: i64[>..] = [1, 2, 3, 4];
        var a = A { b[..] };
        each(3, a, inner[..]) { kept = a.s; };
    }
    print(kept);
}
