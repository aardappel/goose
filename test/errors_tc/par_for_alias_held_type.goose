// error: xs may alias parameter out, which the iterations of this par for write
// Two parameters of different element types are two storages only where
// neither type holds a value of the other (§11.3): an `i64[:]` may be the
// `vals` of a Rec in the `Rec[:]` the loop writes, as it is here, by way
// of a global slice.
import std;
struct Rec { name: u8[16], vals: i64[4] }
const NONE: i64[2] = [0, 0];
var gr: Rec[>..] = [];
var GS: const i64[:] = NONE[..];
fn g(out: Rec[:], xs: const i64[:]) {
    assert(xs.len > 0);
    par for i in out.len { out[i].vals[0] = xs[(i + 1) % xs.len]; }
}
fn main() {
    gr.push(Rec { name: "abcdefghijklmnop", vals: [1, 2, 3, 4] });
    gr.push(Rec { name: "abcdefghijklmnop", vals: [5, 6, 7, 8] });
    GS = gr[1].vals[..];
    g(gr, GS);
    print(gr[0].vals[0]);
}
