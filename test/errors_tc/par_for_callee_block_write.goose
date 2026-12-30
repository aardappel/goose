// error: poke writes through a reference or slice held in what its parameter h is handed, into shared
// As par_for_callee_nested_write, the write made in a block the function
// called passes on.
struct H { s: i64[:], k: i64 }
fn each1<F>(n: i64) { for k in n { F(k); } }
fn poke(h: H, v: i64) { each1(1) { h.s[0] = h.s[0] * 3 + v + it; } }
fn main() {
    var shared: i64[>..] = [0, 0];
    let h = H { s: shared, k: 0 };
    par for i in 4 { poke(h, i + 1); }
    print(shared);
}
