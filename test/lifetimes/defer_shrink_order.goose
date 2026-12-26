// A deferred clear follows the block's statements, its own earlier
// reads and the deferred bodies registered after it (§5.1, §6.6).
fn read_first() {
    var a: u8[>..] = [1];
    let s = a[..];
    defer a.clear();
    print(s[0]);
}

fn main() {
    read_first();
    var a: u8[>..] = [2];
    var b: u8[>..] = [3];
    let s = a[..];
    var p .= b;
    {
        defer p.clear();
        defer print(s[0]);
        p .= a;
        let p = 0;
    }
    let t = b[..];
    { defer { print(t[0]); b.clear(); } }
    print(a.len, " ", b.len);
}
