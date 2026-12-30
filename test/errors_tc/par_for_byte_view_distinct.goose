// error: parameter out of f5 is distinct, but this call may hand it the storage of xs too
// A bytes_of view is the bytes of an array of any type, so it is the one
// slice whose element type does not tell it apart from another (§11.3):
// here the view of the array the loop writes arrives beside a distinct parameter, at the call.
import std;
struct H { v: const u8[:] }
fn f5(out: distinct i64[:], xs: const u8[:]) {
    assert(xs.len >= 8);
    par for i in out.len { out[i] = xs[(i * 8 + 8) % xs.len]; }
}
fn main() { var a: i64[>..] = [1, 2, 3, 4]; let h = H { bytes_of(a) }; f5(a, h.v); print(a[0]); }
