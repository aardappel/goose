// error: defer body names q, which may lead to out, which build returns by name
// q is read back out of h, which holds a reference into out, so the defer's q++ writes the finished result (§§6.6, 7.3).
struct Holder { p: i64& }
fn build() -> i64[] {
    var out: i64[] = [1];
    var h = Holder { p: out[0] };
    let q .= h.p;
    defer { q++; }
    return out;
}
fn main() { print(build()); }
