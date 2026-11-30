// xfail: accepts-invalid
// error: removed element
// rows[0] links into rows[1].values, which the pop removes (§5.1).
struct Row { selected: i64&<u32>?, values: i64[..3] }
fn main() {
    var rows: Row[>..] = [Row { values: [3, 7] }; 2];
    rows[0].selected .= rows[1].values[0];
    rows.pop();
}
