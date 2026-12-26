// xfail: stdout-O0,O2 2 2
// rows[1] is checked against the length of rows (§3.3), also where only the
// constant length of the row is read, so the index after it is not reached.
fn main() {
    var rows: i64[2][>..] = [[1, 2]];
    rows.pop();
    print(rows[1].len, " ", rows[0][1]);
}
