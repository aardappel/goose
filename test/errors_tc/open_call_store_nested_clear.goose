// error: cannot clear out while a is still used: a reference into it was stored there
// The parameter's store comes after the one that emptied `a` of its earlier
// slices, and `p` is `a` (§§5.1, 7.5).
struct A { s: const u8[:] }

fn main() {
    var out: u8[>..] = "abcd";
    var a = A { "zz" };
    fn step(p: A&, x: const u8[:]) {
        a = A { "yy" };
        p.s = x;
        out.clear();
        out.push(77);
        print(a.s[0]);
    }
    step(a, out[..]);
}
