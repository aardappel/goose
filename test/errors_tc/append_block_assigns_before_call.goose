// xfail: accepts-invalid
// error: cannot assign xs
// As append_block_shrinks_before_call, with an assignment of xs (§4.2).
fn make() -> i64[>..] { return [7, 8]; }
fn main() {
    var xs: i64[>..] = [1, 2];
    xs.append({ xs = [5]; make() });
    print(xs);
}
