// error: the bounds of a chunk_at must be the same in every iteration of a par for
// A bounds array made in the body is the iteration's own, so each
// iteration may partition the array differently and two runs overlap
// (§11.3). Compute the bounds before the loop and capture them.
fn bounds_of(k: i64) -> i64[3] { [0, 2 + k, 4] }
fn main() {
    var a: i64[>..] = [0, 0, 0, 0];
    par for k in 2 {
        let b = bounds_of(k);
        let part = a.chunk_at(b, k);
        for &x in part { x = k + 1; }
    }
    print(a);
}
