// error: set writes through a reference or slice held in what its parameter a is handed, into g
// A function handed a root struct writes through what a field of a field
// of it holds (§11.3), which no iteration owns.
struct Inner { s: i64[:] }
root struct A { inner: Inner }

fn set(a: A&, i: i64) { a.inner.s[0] = i; }

fn main() {
    var g: i64[>..] = [7, 7, 7, 7];
    var a = A { Inner { g[..] } };
    par for i in 4 { set(a, i); }
    print(g);
}
