// xfail: stdout-O0,O2 -1
// The start of `a[i..]` is checked against the length of a wherever it is not
// proven to fit (§§3.10, 10.5), also where a reference names i too.
fn main() {
    var a: i64[..4] = [1, 2];
    var i = 3;
    let r .= i;
    print(a[i..].len);
}
