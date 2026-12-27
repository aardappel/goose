// error: variable a may be used before it is assigned
// A break may leave the loop before its last iterations have run (§4.4).
fn f(n: i64) -> i64 {
    var a: i64[4];
    for i in 4 {
        if i == n { break; }
        a[i] = i;
    }
    return a[3];
}
fn main() { print(f(2)); }
