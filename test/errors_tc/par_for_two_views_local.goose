// error: dst and src are both owned at the iteration's index in this par for, but both view a
// Two slices of one local array are two views of it: dst[i] is a[i + 1],
// which iteration i + 1 reads as src[i + 1] (§11.3). Index a itself for
// both, or copy what the loop reads out of it first.
fn main() {
    var a: i64[>..] = [1, 2, 3, 4, 5, 6, 7, 8];
    let dst = a[1..];
    let src = a[..7];
    par for i in dst.len { dst[i] = src[i]; }
    print(a);
}
