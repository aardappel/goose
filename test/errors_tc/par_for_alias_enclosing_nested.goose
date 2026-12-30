// error: a may alias parameter out, which the iterations of this par for write
// A nested function's parameter may be the storage of a variable of the
// function around it, which its body names as well (§11.3).
fn main() {
    var a: i64[>..] = [1, 2, 3, 4];
    fn shift(out: i64[:]) {
        par for i in out.len { out[i] = a[(i + 1) % a.len] + 1; }
    }
    shift(a);
    print(a);
}
