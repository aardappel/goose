// error: cannot clear a (which p may point at) while s is still used
// A break runs the defer with the original p, despite the later declaration. (§5.1, §6.6)
fn main() {
    var a: u8[>..] = [1];
    var b: u8[>..] = [2];
    let s = a[..];
    loop {
        var p .= b;
        defer p.clear();
        p .= a;
        let p .= b;
        break;
    }
    a.push(99);
    print(s[0]);
}
