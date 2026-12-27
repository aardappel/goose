// error: variable a may be used before it is assigned
// The iterations that continue leave their element unwritten (§4.4).
fn main() {
    var a: i64[4];
    for i in 4 {
        if i == 2 { continue; }
        a[i] = i;
    }
    print(a[1]);
}
