// error: variable a may be used before it is assigned
// An index that counts by the loop in two steps of the path writes a diagonal:
// earlier iterations wrote other rows (§4.4).
fn main() {
    var a: i64[4][4];
    a[0][0] = 1;
    for i in 1..4 { a[i][i] = a[i][i - 1]; }
    print(a[0][0]);
}
