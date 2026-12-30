// error: this reads through a reference or slice loaded out of storage, into parameter out, which the iterations of this par for write
// A bytes_of view is the bytes of an array of any type, so it is the one
// slice whose element type does not tell it apart from another (§11.3):
// here the view of the array the loop writes arrives inside a struct passed by value.
import std;
struct H { v: const u8[:] }
fn f2(out: i64[:], h: H) {
    assert(h.v.len >= 8);
    par for i in out.len { out[i] = h.v[(i * 8 + 8) % h.v.len]; }
}
fn main() { var a: i64[>..] = [1, 2, 3, 4]; f2(a, H { bytes_of(a) }); print(a[0]); }
