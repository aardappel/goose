// error: cannot return a value that may point into b: the defer at
// The result of a function value outlives the defers in its body. (§5.1, §6.6)
fn get<F>() -> const u8[:] { return F(); }
fn main() {
    var b: u8[>..] = [1, 2];
    let s = get() {
        defer b.clear();
        b[..]
    };
    b.push(99);
    print(s.len, " ", s[0]);
}
