// chunk_at(bounds, k) checks the whole bounds array on every call: it must
// be non-decreasing and inside the array, so that runs never overlap even
// where another k would have found the fault.
fn main() {
    var a: i64[>..] = [1, 2, 3, 4, 5, 6];
    let good: i64[] = [0, 2, 6];
    print(a.chunk_at(good, 1));
    let bad: i64[] = [0, 4, 2, 6];
    print(a.chunk_at(bad, 0));
}
