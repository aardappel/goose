// The start of `a[i..]` is checked against the length of a wherever it is not
// proven to fit (§§3.10, 10.5), also where a reference names i too.
fn rest(n: i64) {
    var a: i64[..4] = [1, 2];
    var i = n;
    let r .= i;
    print(a[i..].len);
}
fn main() { rest(3); }
