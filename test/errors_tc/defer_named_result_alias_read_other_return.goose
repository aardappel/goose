// xfail: accepts-invalid
// error: which build returns by name
// On return [9], the defer reads alias with out's old length over the returned value (§§6.6, 7.3).
fn build(flag: bool) -> i64[>..] {
    var out: i64[>..] = [1, 2, 3, 4];
    let alias .= out;
    defer { print(alias.len, " ", alias); }
    if flag { return [9]; }
    return out;
}

fn main() { print(build(true)); }
