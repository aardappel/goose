// error: cannot call wipe, which may shrink a while s is still used
// The optional var is not narrowed in the defer, even on this exit. (§5.1, §6.6)
fn wipe(flag: i64?, d: u8[>..]&) { d.clear(); d.push(99); }
fn wipe(flag: i64&, d: u8[>..]&) {}

fn main() {
    var n = 1;
    var flag: i64? = n;
    var a: u8[>..] = [1];
    var b: u8[>..] = [2];
    let s = a[..];
    var p .= b;

    if flag {
        defer wipe(flag, p);
        p .= a;
    }
    print(s[0]);
}
