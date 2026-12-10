// error: cannot call f: it shrinks dst.b while s is still used
// As cycle_result_view_shrink, with the view and the cleared array in two root
// types (§5.1, §7.8, #464).
root struct Src { a: u8[>..] }
root struct Dst { b: u8[>..] }
recursive fn f(src: Src&, dst: Dst&, s: const u8[:], n: i64) -> const u8[:] {
    if n == 0 {
        dst.b.clear();
        print(s.len);
        return dst.b[..];
    }
    let t = f(src, dst, s, 0);
    return f(src, dst, t, 0);
}
fn main() {
    var src = Src { [1] };
    var dst = Dst { [2] };
    let t = f(src, dst, src.a[..], 1);
    print(t.len);
}
