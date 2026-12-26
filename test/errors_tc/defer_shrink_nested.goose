// error: cannot clear a (which q may point at) while s is still used
// A nested function captures the local bound when the deferred body runs. (§5.1, §6.6)
fn main() {
    var a: u8[>..] = [1];
    var b: u8[>..] = [2];
    let s = a[..];
    var p .= b;
    {
        defer {
            let q .= p;
            fn cut() { q.clear(); q.push(99); }
            cut();
        }
        p .= a;
    }
    print(s[0]);
}
