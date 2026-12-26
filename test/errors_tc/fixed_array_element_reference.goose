// xfail: accepts-invalid
// error: variable a may be used before it is assigned
// Nothing assigns a, so no reference to an element of it may be taken, also
// to write through it (§4.4).
fn set(x: i64&) { x = 5; }
fn main() {
    var a: i64[2];
    set(a[0]);
}
