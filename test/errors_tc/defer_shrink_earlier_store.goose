// error: cannot clear a (which q may point at) while s is still used
// The deferred rebind runs before the deferred clear. (§5.1, §6.6)
fn main() {
    var a: u8[>..] = [1];
    var b: u8[>..] = [2];
    let s = a[..];
    var p .= b;
    var q .= b;

    defer print(s[0]);
    defer { q.clear(); q.push(99); }
    defer q .= p;
    p .= a;
}
