// error: variable f may be used before it is assigned
// The iterations write what the later ones read, but nothing writes f[1],
// which the first two read (§4.4).
fn main() {
    var f: i64[20];
    f[0] = 0;
    for i in 2..20 { f[i] = f[i - 1] + f[i - 2]; }
    print(f[19]);
}
