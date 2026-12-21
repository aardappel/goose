// error: xs may alias parameter out, which the iterations of this par for write
// A bytes_of view is the bytes of an array of any type, so it is the one
// slice whose element type does not tell it apart from another (§11.3):
// here the view of the array the loop writes arrives out of a global slice.
import std;
fn f(out: i64[:], xs: const u8[:]) {
    assert(xs.len >= 8);
    par for i in out.len { out[i] = xs[(i * 8 + 8) % xs.len]; }
}
var garr: i64[>..] = [1, 2, 3, 4];
var G: const u8[:] = "12345678";
fn main() { G = bytes_of(garr); f(garr, G); print(garr[0]); }
