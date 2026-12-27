// error: variable a may be used before it is assigned
// A compound assignment reads the element it writes (§4.4).
fn main() {
    var a: i64[2];
    a[0] += 1;
    print(a[0]);
}
