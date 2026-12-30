// error: this reads through a reference or slice loaded out of storage, into a
// A reference to a slice variable reads the slice the variable holds
// (§11.3): a[i + 1] through sr, while another iteration writes it.
fn main() {
    var a: i64[>..] = [1, 2, 3, 4];
    var s: const i64[:] = a;
    let sr = &s;
    par for i in 4 { a[i] = sr[(i + 1) % 4] + 1; }
    print(a);
}
