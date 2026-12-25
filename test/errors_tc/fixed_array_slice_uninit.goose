// xfail: accepts-invalid
// error: variable a may be used before it is assigned
// Nothing assigns a, so no slice of it may be taken (§4.4).
fn main() {
    var a: i64[2];
    let s = a[..];
    print(s);
}
