// error: parameter dst of shift is distinct, but this call may hand it the storage of src too
// A nested function's distinct parameter may still be a parameter of its
// enclosing function. The two are arguments of different calls (§7.1).
fn shift(dst: distinct i64[:], src: const i64[:]) {
    par for i in dst.len { dst[i] = src[(i + 1) % src.len]; }
}
fn process(dst: i64[:]) {
    fn inner(src: distinct i64[:]) { shift(dst, src); }
    inner(dst);
}
fn main() {
    var a: i64[4] = [1, 2, 3, 4];
    process(a);
    print(a);
}
