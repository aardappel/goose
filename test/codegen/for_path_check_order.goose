// The indices on the path to a loop's sequence are evaluated and checked in
// order (§2): both are too large here, and rows' comes first.
fn total(rows: ((i64[3])[2])[:], at: i64[:], i: i64, j: i64) -> i64 {
    var n = 0;
    for x in rows[i][at[j]] { n += x; }
    return n;
}
fn main() {
    let rows = [[[1, 2, 3], [4, 5, 6]]];
    let at = [0, 1];
    print(total(rows, at, 0, 1));
    print(total(rows, at, 7, 9));
}
