// error: variable a may be used before it is assigned
// The loop writes every other element (§4.4).
fn main() {
    var a: i64[8];
    for i in 4 { a[i * 2] = 1; }
    print(a[1]);
}
