// error: bump writes through a reference or slice held in what its parameter h is handed, into shared
// As par_for_stored_reference_increment, the increment made by a function
// handed the element.
struct H { r: i64&, k: i64 }
fn bump(h: H&) { h.r++; }
fn main() {
    var shared = 0;
    var hs: H[>..] = [];
    for i in 4 { hs.push(H { r: shared, k: i }); }
    var out: i64[4] = [0; 4];
    par for i in 4 { bump(hs[i]); out[i] = shared * 10 + i; }
    print(out, " ", shared);
}
