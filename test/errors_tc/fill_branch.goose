// error: variable a may be used before it is assigned
// One branch writes an element, the other does not (§4.4).
fn f(c: bool) -> i64 {
    var a: i64[2];
    if c { a[0] = 1; a[1] = 2; } else { a[0] = 3; }
    return a[1];
}
fn main() { print(f(true)); }
