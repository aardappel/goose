// xfail: stdout-O0,O2 2 [1, 20]
// The break abandons the new contents, so xs is empty after the loop (§§4.4, 7.3).
fn main() {
    var xs: i64[>..] = [10, 20, 30];
    let stop = true;
    loop {
        xs = [1, if stop { break; } else { 2 }];
    }
    print(xs.len, " ", xs);
}
