// error: this reads through a reference or slice loaded out of storage, into out, which the iterations of this par for write
// A nested function that is handed the holder and also names it reads there
// what it stored through the parameter (§§7.5, 11.3).
struct A { s: i64[:] }

fn main() {
    var b:   i64[>..] = [3, 4, 5, 6];
    var out: i64[>..] = [1, 2, 3, 4];
    var a = A { b[..] };
    fn step(p: A&, x: i64[:]) {
        p.s = x;
        let o = out[..];
        par for i in 4 { o[i] = a.s[3 - i]; }
    }
    step(a, out[..]);
    print(out);
}
