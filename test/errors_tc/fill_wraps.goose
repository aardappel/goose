// error: variable a may be used before it is assigned
// The index is a u8, whose arithmetic wraps: a[i - 1] is a[255] first (§4.4).
fn main() {
    var a: i64[256];
    for i: u8 in 0..4 { a[i - 1] = 1; }
    print(a[2]);
}
