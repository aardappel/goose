// error: xs may alias parameter out, which the iterations of this par for write
// A bytes_of view is the bytes of an array of any type, so it is the one
// slice whose element type does not tell it apart from another (§11.3):
// here the view of the array the loop writes arrives as one arm of an if.
import std;
fn f(out: i64[:], xs: const u8[:]) {
    assert(xs.len >= 8);
    par for i in out.len { out[i] = xs[(i * 8 + 8) % xs.len]; }
}
fn main() { var a: i64[>..] = [1, 2, 3, 4]; var o: u8[>..] = [1, 2, 3, 4, 5, 6, 7, 8]; let v = if a.len > 2 { bytes_of(a) } else { o[..] }; f(a, v); print(a[0]); }
