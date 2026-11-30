// xfail: accepts-invalid
// error: which build returns by name
// alias names out by the time the defer runs, so increment writes the finished result (§§6.6, 7.3).
fn increment(xs: i64[]&) { xs[0]++; }
fn build() -> i64[] {
    var out: i64[] = [1];
    var spare: i64[] = [2];
    var alias .= spare;
    defer increment(alias);
    alias .= out;
    return out;
}
fn main() { print(build()); }
