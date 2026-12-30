// The nested functions are reachable, but neither reads the old slice.
fn main() {
    var data: u8[>..] = [1, 2];
    let view = data[0..1];
    print(view.len);
    recursive fn a(n: i64) { if n > 0 { b(n - 1); } }
    recursive fn b(n: i64) { if n > 0 { a(n - 1); } else { print(data.len); } }
    data.clear();
    a(1);
}
