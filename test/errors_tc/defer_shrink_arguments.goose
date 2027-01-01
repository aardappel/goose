// error: cannot call clear_read: it shrinks b while s is still used
// A deferred call gets the slice that p supplies at the exit. (§5.1, §6.6)
fn clear_read(d: u8[>..]&, s: const u8[:]) {
    d.clear();
    d.push(99);
    print(s[0]);
}
fn main() {
    var a: u8[>..] = [1];
    var b: u8[>..] = [2];
    var p .= a;
    {
        defer clear_read(b, p[..]);
        p .= b;
    }
}
