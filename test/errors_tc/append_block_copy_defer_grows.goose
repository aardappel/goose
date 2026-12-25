// xfail: accepts-invalid
// error: cannot push into xs
// A non-fixed copy appended to xs is built in xs as a call's result is (§4.2).
fn main() {
    let g: i64[>..] = [7, 8];
    var xs: i64[>..] = [1, 2];
    xs.append({ defer xs.push(3); copy(g) });
    print(xs);
}
