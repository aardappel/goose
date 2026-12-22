// error: parameter src of shift is distinct, but this call may hand it the storage of dst too
// Either branch can supply the distinct argument (§7.1).
fn shift(dst: i64[:], src: distinct const i64[:]) {
    par for i in dst.len { dst[i] = src[(i + 1) % src.len]; }
}
fn process(dst: distinct i64[:], src: i64[:], flag: bool) {
    let mix = if flag { src } else { dst };
    shift(dst, mix);
}
fn main() {
    var a: i64[4] = [1, 2, 3, 4];
    var b: i64[4] = [5, 6, 7, 8];
    process(a, b, false);
    print(a);
}
