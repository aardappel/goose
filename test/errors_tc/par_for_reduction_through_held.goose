// error: into parameter xs, which may alias total, which the iterations of this par for write
// A reduction's variable read through a reference that the elements of a
// slice parameter hold (§11.3).
struct H { r: const i64& }
fn main() {
    var total = 1;
    var hs: H[>..] = [];
    for i in 4 { hs.push(H { r: total }); }
    fn g(xs: H[:]) {
        par for i in xs.len { total += xs[i].r + i; }
    }
    g(hs);
    print(total);
}
