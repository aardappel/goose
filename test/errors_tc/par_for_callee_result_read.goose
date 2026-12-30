// error: mid reads through a reference or slice loaded out of storage, into a
// As par_for_callee_passes_holder, the slice coming back as a call's
// result.
struct H { s: const i64[:] }
fn view(h: const H&) -> const i64[:] { return h.s; }
fn main() {
    var a: i64[4] = [1, 2, 3, 4];
    let h = H { s: a };
    fn mid(k: i64) -> i64 { let s = view(h); return s[k]; }
    par for i in 4 { a[i] = mid((i + 1) % 4) * 10 + i; }
    print(a);
}
