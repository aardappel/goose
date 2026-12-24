// xfail: accepts-invalid
// error: variable a may be used before it is assigned
// Nothing assigns a, and a local that may be uninitialized is not read, nor is
// an element of one (§4.4).
fn main() {
    var a: i64[2];
    print(a[1]);
}
