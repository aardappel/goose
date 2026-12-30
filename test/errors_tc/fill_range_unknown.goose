// error: variable a may be used before it is assigned
// How far the loop runs is known only at run time (§4.4).
fn f(n: i64) -> i64 {
    var a: i64[4];
    for i in n { a[i] = i; }
    return a[3];
}
fn main() { print(f(2)); }
