// xfail: accepts-invalid
// error: variable a may be used before it is assigned
// Storing to every element does not assign a fixed array, and a store to an
// element of an unassigned one is an error itself (§4.4).
fn main() {
    var a: i64[4];
    for i in 4 { a[i] = i; }
}
