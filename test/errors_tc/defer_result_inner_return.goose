// xfail: accepts-invalid
// error: which build returns by name
// The inner block's defer runs at return out and writes through first (§§6.6, 7.3).
fn build(early: bool) -> i64[] {
    var out: i64[] = [1];
    let first .= out[0];
    {
        defer { first++; }
        if early { return out; }
    }
    return out;
}

fn main() { print(build(true)); }
