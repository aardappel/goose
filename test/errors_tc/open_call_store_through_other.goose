// error: storing a reference rooted at inner, which does not outlive the destination
// `a` gets the slice from `c`, which the loop fills last: it reaches the
// block two iterations later (§§7.5, 9.5).
struct A { s: i64[:] }

fn each<F: fn(i64)>(a: A&, c: A&, y: i64[:]) {
    for i in 3 { F(i); a.s = c.s; c.s = y; }
}

fn main() {
    var b: i64[>..] = [3, 4, 5, 6];
    var kept = b[..];
    {
        var inner: i64[>..] = [1, 2, 3, 4];
        var a = A { b[..] };
        var c = A { b[..] };
        each(a, c, inner[..]) { kept = a.s; };
    }
    print(kept);
}
