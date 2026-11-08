// error: n is accumulated with ++ in this par for, so its value is final only after the loop
fn main() {
    var n = 0;
    var seen: i64[>..] = [0, 0, 0, 0];
    par for &s in seen { n++; s = n; }
    print(n);
}
