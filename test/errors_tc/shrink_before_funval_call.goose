// error: shrinks arr while s
fn helper<F: fn()>(arr: u8[>..<]&) {
    arr.pop();
    F();
}

fn main() {
    var arr: u8[>..<] = [42];
    let s = arr[..];
    helper(arr) { print(s[0]); };
}
