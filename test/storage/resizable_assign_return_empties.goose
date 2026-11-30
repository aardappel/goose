// xfail: stdout-O0,O2 2 [1, 20]
// The return abandons the assignment's new contents, so the caller's xs is left empty (§§4.4, 7.3).
fn replace(xs: i64[>..<]&, stop: bool) {
    xs = [1, if stop { return; } else { 2 }];
}
fn main() {
    var xs: i64[>..<] = [10, 20, 30];
    replace(xs, true);
    print(xs.len, " ", xs);
}
