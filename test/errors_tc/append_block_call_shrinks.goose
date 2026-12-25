// xfail: accepts-invalid
// error: cannot call drop, which shrinks xs
// As append_block_shrinks_before_call, with the shrink in a function that the
// earlier statement calls (§4.2).
fn drop(a: i64[>..]&) { a.clear(); }
fn make() -> i64[>..] { return [7, 8]; }
fn main() {
    var xs: i64[>..] = [1, 2];
    xs.append({ drop(xs); make() });
    print(xs);
}
