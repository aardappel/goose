// error: cannot clear data while view is still used
// A forward reference closes the cycle. The captured view is read only
// through the second declaration, after the clear.
fn main() {
    var data: u8[>..] = [1, 2];
    let view = data[0..1];
    recursive fn a(n: i64) { if n > 0 { b(n - 1); } }
    recursive fn b(n: i64) { if n > 0 { a(n - 1); } else { print(view.len); } }
    data.clear();
    a(1);
}
