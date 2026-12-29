// error: xs may alias parameter out, which the iterations of this par for write
// A bytes_of view is the bytes of an array of any type, so it is the one
// slice whose element type does not tell it apart from another (§11.3):
// here the view of the array the loop writes arrives out of a struct passed by reference.
import std;
fn f(out: i64[:], xs: const u8[:]) {
    assert(xs.len >= 8);
    par for i in out.len { out[i] = xs[(i * 8 + 8) % xs.len]; }
}
struct H { v: const u8[:] }
fn mid(out: i64[:], h: const H&) { f(out, h.v); }
fn main() { var a: i64[>..] = [1, 2, 3, 4]; let h = H { bytes_of(a) }; mid(a, h); print(a[0]); }
