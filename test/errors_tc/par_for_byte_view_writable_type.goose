// error: xs is storage the iterations of this par for write
// A bytes_of view is the bytes of an array of any type, so it is the one
// slice whose element type does not tell it apart from another (§11.3):
// here the view of the array the loop writes arrives to a parameter not declared const.
import std;
fn f3(out: i64[:], xs: u8[:]) {
    assert(xs.len >= 8);
    par for i in out.len { out[i] = xs[(i * 8 + 8) % xs.len]; }
}
fn main() { var a: i64[>..] = [1, 2, 3, 4]; f3(a, bytes_of(a)); print(a[0]); }
