// error: mid reads through a reference or slice loaded out of storage, into a
// A function that hands a holder on is one that reads through it (§11.3).
struct H { s: const i64[:] }
fn peek(h: const H, k: i64) -> i64 { return h.s[k]; }
fn main() {
    var a: i64[4] = [1, 2, 3, 4];
    let h = H { s: a };
    fn mid(k: i64) -> i64 { return peek(h, k); }
    par for i in 4 { a[i] = mid((i + 1) % 4) * 10 + i; }
    print(a);
}
