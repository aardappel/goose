// error: xs may alias garr, which the iterations of this par for write
// A bytes_of view is the bytes of an array of any type, so it is the one
// slice whose element type does not tell it apart from another (§11.3):
// here the view of the array the loop writes arrives of a global the loop writes itself.
import std;
var garr: i64[>..] = [1, 2, 3, 4];
fn f4(xs: const u8[:]) {
    assert(xs.len >= 8);
    par for i in garr.len { garr[i] = xs[(i * 8 + 8) % xs.len]; }
}
struct H { v: const u8[:] }
fn main() { let h = H { bytes_of(garr) }; f4(h.v); print(garr[0]); }
