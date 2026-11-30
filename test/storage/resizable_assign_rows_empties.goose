// xfail: stdout-O0,O2 2 1869376614
// The abandoned assignment leaves rows empty, so no row is read from the old string bytes (§§4.4, 7.3).
fn replace(rows: (u8[])[>..]&, stop: bool) {
    rows = [str("a"), if stop { return; } else { str("b") }];
}
fn main() {
    var rows: (u8[])[>..] = [str("hello"), str("world"), str("again")];
    replace(rows, true);
    var total = 0;
    for row in rows { total += row.len; }
    print(rows.len, " ", total);
}
