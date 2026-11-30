// xfail: accepts-invalid
// error: which build returns by name
// The defer pushes through alias after build returned out, so the extra element is read as the next row's header (§§6.6, 7.3).
fn build() -> i64[] {
    var out: i64[>..] = [1, 2];
    let alias .= out;
    defer { alias.push(4294967296 * 7 + 3); }
    return out;
}

fn main() {
    var rows: (i64[])[>..] = [];
    rows.push(build());
    rows.push([5, 6]);
    for row in rows { print(row.len, " ", row); }
}
