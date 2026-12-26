// error: cannot clear a (which p may point at) while s is still used
// A nested function called before the defer still reads p when the
// deferred call runs (§5.1, §6.6).
fn main() {
    var a: u8[>..] = [1];
    var b: u8[>..] = [2];
    var p .= b;
    let s = a[..];
    fn cut() { p.clear(); }
    {
        cut();
        defer cut();
        p .= a;
    }
    print(s[0]);
}
