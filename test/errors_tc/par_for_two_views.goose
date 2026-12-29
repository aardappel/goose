// error: dst and src are both owned at the iteration's index in this par for
// Two slice parameters may be views of one array, offset from each other,
// at some call: equal indices into the two need not be one element, so
// iteration i's write to dst[i] may be iteration i + 1's read of src[i]
// (§11.3). Declaring one of them distinct moves the question to the calls
// (distinct_same_storage.goose).
fn shift(dst: i64[:], src: const i64[:]) {
    par for i in dst.len { dst[i] = src[i]; }
}
fn main() {
    var a: i64[>..] = [1, 2, 3, 4, 5, 6, 7, 8];
    shift(a[1..], a[..7]);
    print(a);
}
