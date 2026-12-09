// error: cannot clear arr
fn main() {
    var arr: u8[>..<] = [42];
    let s = arr[..];
    defer { print(s[0]); }
    arr.clear();
}
