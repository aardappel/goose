// xfail: accepts-invalid
// error: which build returns by name
// At the exit, replace points h.p at out[0], and its own defer writes through it (§§6.6, 7.3).
struct Holder { p: i64& }

fn replace(h: Holder&, target: i64&) {
    defer { h.p++; }
    h.p .= target;
}

fn build() -> i64[] {
    var out: i64[] = [1];
    var spare: i64[] = [2];
    var h = Holder { p: spare[0] };
    let alias .= out;
    defer replace(h, alias[0]);
    return out;
}
fn main() { print(build()); }
