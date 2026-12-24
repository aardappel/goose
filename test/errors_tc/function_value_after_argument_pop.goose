// xfail: accepts-invalid
// error: cannot pop v while s is still used
// The trailing block names s and runs after the argument has shrunk v, so s
// is used later in the shrink's own statement (§5.1).
fn apply<F>(a: i64) -> i64 { return F(); }
fn main() {
    var v: i64[>..] = [1];
    let s = v[..];
    print(apply(v.pop()) { s[0] });
}
