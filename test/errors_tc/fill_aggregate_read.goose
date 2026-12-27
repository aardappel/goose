// error: variable a may be used before it is assigned
// Until every element is written the array is not assigned (§4.4).
fn main() {
    var a: i64[4];
    for i in 3 { a[i] = i; }
    print(a);
}
