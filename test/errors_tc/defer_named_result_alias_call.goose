// xfail: accepts-invalid
// error: which build returns by name
// The deferred forward(alias) pushes onto out after build returned it (§§6.6, 7.3).
fn grow(xs: i64[>..]&) { xs.push(42); }
fn forward(xs: i64[>..]&) { grow(xs); }
fn build() -> i64[>..] {
    var out: i64[>..] = [];
    let alias .= out;
    forward(alias);
    defer forward(alias);
    return out;
}
fn main() { print(build()); }
