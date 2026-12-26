// error: cannot return a value that may point into a: the defer at
// The deferred receiver can be rebound to the returned slice's array. (§5.1, §6.6)
fn f(a: u8[>..]&, b: u8[>..]&) -> const u8[:] {
    var p .= b;
    defer p.clear();
    p .= a;
    return a[..];
}

fn main() {
    var a: u8[>..] = [1];
    var b: u8[>..] = [2];
    let s = f(a, b);
    a.push(99);
    print(s[0]);
}
