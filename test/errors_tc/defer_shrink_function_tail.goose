// error: cannot return a value that may point into b: the defer at
// A tail carries its view past the deferred clear, as a return does. (§5.1, §6.6)
fn f(b: u8[>..]&) -> const u8[:] {
    defer b.clear();
    b[..]
}
fn main() {
    var b: u8[>..] = [1, 2];
    let s = f(b);
    b.push(99);
    print(s.len, " ", s[0]);
}
