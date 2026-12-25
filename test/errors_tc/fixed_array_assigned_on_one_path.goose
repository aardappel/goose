// xfail: accepts-invalid
// error: variable a may be used before it is assigned
// A path on which c is false leaves a unassigned, so its elements may not be
// read after the `if` (§4.4).
fn first(c: bool) -> i64 {
    var a: i64[2];
    if c { a = [1, 2]; }
    return a[0];
}
fn main() { print(first(true)); }
