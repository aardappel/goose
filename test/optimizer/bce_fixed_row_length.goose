// xfail: stdout-O0,O2 2 2
// rows[1] is checked against the length of rows (§3.3), also where only the
// constant length of the row is read, so the index after it is not reached.
fn show(n: i64) {
    var rows: i64[2][>..] = [[1, 2]];
    rows.pop();
    print(rows[n].len, " ", rows[n - 1][1]);
}
fn main() { show(1); }
