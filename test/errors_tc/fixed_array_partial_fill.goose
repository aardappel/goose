// xfail: accepts-invalid
// error: variable a may be used before it is assigned
// Reading only the elements that were stored to does not help: the array as a
// whole was never assigned (§4.4).
fn main() {
    var a: i64[4];
    a[0] = 5;
    a[3] = 6;
    print(a[0] + a[3]);
}
