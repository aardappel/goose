// error: defer body names out, which build returns by name
// The defer replaces out after build returned it, so the caller's count no longer describes it (§§6.6, 7.3).
fn build() -> i64[>..] {
    var out: i64[>..] = [1, 2];
    defer { out = [3, 4, 5]; }
    return out;
}
fn main() { print(build()); }
