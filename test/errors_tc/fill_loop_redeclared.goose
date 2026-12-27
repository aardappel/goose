// error: variable a may be used before it is assigned
// Each iteration declares the array anew, with nothing written (§4.4).
fn main() {
    for k in 2 {
        var a: i64[2];
        if k == 1 { print(a[0]); }
        a[0] = k;
    }
}
