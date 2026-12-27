// error: variable a may be used before it is assigned
// Each iteration has an array of its own, in which the earlier ones wrote
// nothing (§4.4).
fn main() {
    for i in 4 {
        var a: i64[4];
        if i > 0 { print(a[i - 1]); }
        a[i] = 1;
    }
}
