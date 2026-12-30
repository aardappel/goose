// error: a is both indexed and chunked at the iteration's index in this par for
// The element a[i] and the chunk a.chunk(i, 2) are each disjoint across
// iterations, but not from each other: a[1] is in a.chunk(0, 2) (§11.3).
// An array is owned one way in a loop.
fn main() {
    var a: i64[>..] = [0, 0, 0, 0];
    par for i in 2 {
        a[i] = 1;
        let part = a.chunk(i, 2);
        part[1] = 2;
    }
    print(a);
}
