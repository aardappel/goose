// error: this path writes through a reference or slice loaded out of storage, into shared
// A reference stored in the iteration's own element leads to storage it
// does not own (§11.3): ++ through it writes shared in every iteration, as
// an assignment through it would.
struct H { r: i64&, k: i64 }
fn main() {
    var shared = 0;
    var hs: H[>..] = [];
    for i in 4 { hs.push(H { r: shared, k: i }); }
    var out: i64[4] = [0; 4];
    par for &h, i in hs { h.r++; out[i] = shared * 10 + i; }
    print(out, " ", shared);
}
