// xfail: accepts-invalid
// error: variable a may be used before it is assigned
// An array of numbers may be filled by element, but an element nothing has
// written is not read (§4.4).
fn main() {
    var a: i64[2];
    print(a[1]);
}
