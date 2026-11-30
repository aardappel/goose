// xfail: accepts-invalid
// error: which build returns by name
// first names out[0], so the defer's first++ writes the finished result (§§6.6, 7.3).
fn build() -> i64[] {
    var out: i64[>..] = [41, 42];
    let first .= out[0];
    defer { first++; }
    return out;
}
fn main() { print(build()); }
