// error: sr is storage the iterations of this par for write
// As par_for_length_through_reference, for a slice in a slot an iteration
// assigns: its length is the slot's.
struct H { s: const i64[:], k: i64 }
fn main() {
    let buf: i64[4] = [1, 2, 3, 4];
    var hs: H[>..] = [];
    for i in 4 { hs.push(H { s: buf, k: i }); }
    var out: i64[4] = [0; 4];
    let sr = &hs[2].s;
    par for i in 4 {
        hs[i].s = hs[i].s[..i];
        out[i] = sr.len;
    }
    print(out);
}
