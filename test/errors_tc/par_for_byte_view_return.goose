// error: xs is storage the iterations of this par for write
// A bytes_of view is the bytes of an array of any type, so it is the one
// slice whose element type does not tell it apart from another (§11.3):
// here the view of the array the loop writes arrives as a function's result.
import std;
fn f(out: i64[:], xs: const u8[:]) {
    assert(xs.len >= 8);
    par for i in out.len { out[i] = xs[(i * 8 + 8) % xs.len]; }
}
fn view(xs: const i64[:]) -> const u8[:] { return bytes_of(xs); }
fn main() { var a: i64[>..] = [1, 2, 3, 4]; f(a, view(a)); print(a[0]); }
