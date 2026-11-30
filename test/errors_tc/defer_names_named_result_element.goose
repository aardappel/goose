// xfail: accepts-invalid
// error: defer body names out, which build returns by name
// out[0] names out, which build returns by name, so the defer may not use it (§§6.6, 7.3).
fn build() -> i64[] {
    var out: i64[] = [41, 42];
    defer { out[0]++; }
    return out;
}
fn main() { print(build()); }
