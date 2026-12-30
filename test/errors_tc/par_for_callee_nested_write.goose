// error: poke writes through a reference or slice held in what its parameter e is handed, into shared
// The write through the slice the argument holds is made by a function
// nested in the one called (§11.3).
struct H { s: i64[:], r: i64&?, k: i64 }

fn poke(e: H&, v: i64) { let t = e.s; fn w(v: i64) { t[0] = t[0] * 3 + v; } w(v); }
fn main() {
    var shared: i64[>..] = [0, 0];
    var hs: H[>..] = [];
    for i in 4 { hs.push(H { s: shared, r: shared[1], k: i }); }
    par for i in 4 { poke(hs[i], i + 1); }
    print(shared);
}
