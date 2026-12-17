// A call balanced for one parameter's array stays balanced beside an
// unbalanced shrink of another parameter's array of another element type,
// which cannot be the same array whatever the call sites pass (§5.2).
fn work(a: u8[>..<]&, b: i32[>..<]&) {
    let n = a.len;
    a.push(1);
    a.resize(n);
    b.clear();
}
fn transfer(a: u8[>..<]&, b: i32[>..<]&) -> u8 {
    let s = a[..];
    work(a, b);
    return s[0];
}
fn main() {
    var x: u8[>..<]  = [1];
    var y: i32[>..<] = [2];
    print(transfer(x, y), " ", y.len);
}
