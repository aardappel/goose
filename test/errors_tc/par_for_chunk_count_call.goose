// error: the count of a chunk must be the same in every iteration of a par for
// A chunk's partition is the loop's (§11.3): a count that a nested function
// computes from the index differs between iterations, whose chunks then
// overlap.
fn main() {
    var a: i64[>..] = [0, 0, 0, 0];
    par for i in 2 {
        fn cnt() -> i64 { return i + 1; }
        let c = a.chunk(i, cnt());
        for &x in c { x = x * 10 + i + 1; }
    }
    print(a);
}
