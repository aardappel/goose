// error: xs is storage the iterations of this par for write
// A bytes_of view is the bytes of an array of any type, so it is the one
// slice whose element type does not tell it apart from another (§11.3):
// here the view of the array the loop writes arrives as a recursive function's result.
import std;
fn f(out: i64[:], xs: const u8[:]) {
    assert(xs.len >= 8);
    par for i in out.len { out[i] = xs[(i * 8 + 8) % xs.len]; }
}
recursive fn pick(xs: const i64[:], n: i64) -> const u8[:] { if n > 0 { return pick(xs, n - 1); } return bytes_of(xs); }
fn main() { var a: i64[>..] = [1, 2, 3, 4]; f(a, pick(a, 3)); print(a[0]); }
