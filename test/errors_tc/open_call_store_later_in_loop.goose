// error: storing a reference rooted at inner, which does not outlive the destination
// The store comes after the block in the callee's loop, so the block's next
// call reads it (§§7.5, 9.5).
struct A { s: i64[:] }

fn each<F: fn(i64)>(a: A&, x: i64[:]) {
    for i in 2 { F(i); a.s = x; }
}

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
