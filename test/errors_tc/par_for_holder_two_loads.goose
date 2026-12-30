// error: peek2 reads through a reference or slice loaded out of storage, into a
// What an argument holds is followed to any depth (§11.3): a holder of a
// reference to a holder of a slice of a.
struct H { s: const i64[:] }
struct H2 { inner: const H& }
fn peek2(h2: H2, k: i64) -> i64 { return h2.inner.s[k]; }
fn main() {
    var a: i64[4] = [1, 2, 3, 4];
    let h = H { s: a };
    let h2 = H2 { inner: h };
    par for i in 4 { a[i] = peek2(h2, (i + 1) % 4) * 10 + i; }
    print(a);
}
