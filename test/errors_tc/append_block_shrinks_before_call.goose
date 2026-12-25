// xfail: accepts-invalid
// error: cannot pop xs
// The appended value is being built from the start of the argument, so the
// statement before the call may not shrink xs (§4.2).
fn make() -> i64[>..] { return [7, 8]; }
fn main() {
    var xs: i64[>..] = [1, 2];
    xs.append({ xs.pop(); make() });
    print(xs);
}
