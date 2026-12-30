// error: n is accumulated with += elsewhere in this par for body
fn main() {
    var n = 0;
    par for i in 4 { n += i; n *= 2; }
    print(n);
}
