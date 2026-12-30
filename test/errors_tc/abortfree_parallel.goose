// error: abortfree fn fill may abort: nothing shows d.len >= 8
// error: abortfree fn all calls each_row, which may abort: nothing shows row.len > 1
// The body of a `par for` runs inside the function the loop is in (§7.19).
abortfree fn fill(d: i64[>..]&) {
    par for i in d.len {
        assert(d.len >= 8);
        d[i] = i;
    }
}
fn each_row(d: i64[>..]&, n: i64) {
    par for y in n {
        let row = d.chunk(y, n);
        assert(row.len > 1);
        for &x in row { x += 1; }
    }
}
abortfree fn all(d: i64[>..]&, n: i64) { each_row(d, n); }
fn main() {
    var d: i64[>..] = [];
    for i in hardware_threads() * 8 { d.push(i); }
    fill(d);
    all(d, hardware_threads());
    print(d);
}
