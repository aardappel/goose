// xfail: stdout-O0,O2 2 [1, 20]
// The defer runs after the return abandoned the new contents, so it sees xs empty (§§4.4, 6.6).
fn show(xs: i64[>..]&) { print(xs.len, " ", xs); }
fn make(stop: bool) {
    var xs: i64[>..] = [10, 20, 30];
    let alias .= xs;
    defer show(alias);
    xs = [1, if stop { return; } else { 2 }];
}
fn main() { make(true); }
