// error: cannot call f: it shrinks src.b while s is still used
// The back edge passes f's own result, a view of src.b, where the entry call
// passed src.a, and the base case clears src.b while s is still used (§5.1,
// §7.8).
root struct Src { a: u8[>..], b: u8[>..] }
recursive fn f(src: Src&, s: const u8[:], n: i64) -> const u8[:] {
    if n == 0 {
        src.b.clear();
        print(s.len);
        src.b.push(1);
        return src.b[..];
    }
    let t = f(src, s, 0);
    return f(src, t, 0);
}
fn main() {
    var src = Src { [1], [2] };
    let t = f(src, src.a[..], 1);
    print(t.len);
}
