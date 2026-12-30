// error: cannot clear b on leaving the block (the defer at
// A store after the defer points s into b, which the defer clears as the block
// exits, and s is read after it (§5.1, §6.6, #588).
fn put(p: u8[:]&, b: u8[>..]&) {
    p = b[..];
}

fn main() {
    var a: u8[>..] = [1, 2, 3, 4, 5];
    var b: u8[>..] = [];
    b.append("hello");
    let s = a[..];
    {
        defer b.clear();
        put(s, b);
    }
    b.append("XY");
    print(s.len, " ", s);
}
