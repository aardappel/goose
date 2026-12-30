// Outside a marked loop, chunk_at checks the whole bounds array on each
// call, including pairs of endpoints beyond the requested run.
fn main() {
    var a: i64[>..] = [1, 2, 3, 4, 5, 6];
    let good: i64[] = [0, 2, 6];
    print(a.chunk_at(good, 1));
    let bad: i64[] = [0, 4, 2, 6];
    print(a.chunk_at(bad, 0));
}
