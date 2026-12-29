// error: the count of a chunk must be the same in every iteration of a par for
// Chunks are disjoint only within one partition: a.chunk(0, 1) is all of
// a, which overlaps a.chunk(1, 2) (§11.3). The count is an expression of
// what the loop captures, never of the index or of the body's variables.
fn main() {
    var a: i64[>..] = [0, 0, 0, 0];
    par for k in 2 {
        let part = a.chunk(k, k + 1);
        for &x in part { x = k; }
    }
    print(a);
}
