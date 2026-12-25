// xfail: accepts-invalid
// error: cannot clear xs
// xs has not received the appended value when the defer runs, so the defer
// may not shrink xs (§§4.2, 6.6).
fn make() -> i64[>..] { return [7, 8]; }
fn main() {
    var xs: i64[>..] = [1, 2];
    xs.append({ defer xs.clear(); make() });
    print(xs);
}
