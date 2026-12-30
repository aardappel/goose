// error: variable f may be used before it is assigned
// An earlier iteration may have left its element unwritten (§4.4).
fn main() {
    var f: i64[8];
    f[0] = 1;
    for i in 1..8 {
        if i % 2 == 0 { f[i] = f[i - 1]; }
    }
    print(f[0]);
}
