// error: variable a may be used before it is assigned
// A slice may read every element it views, so it waits for them all (§4.4).
fn main() {
    var a: i64[2];
    a[0] = 1;
    let s = a[..];
    print(s[1]);
}
