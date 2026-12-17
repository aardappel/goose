// error: cannot clear dst.b while s is still used
// main passes s a view of src.a, and src.a and dst.b are fields of two
// different root types. But the second recursive call passes t, the first
// call's result, which views dst.b, so f clears dst.b while s views it
// (§5.1, §7.8, §9.2, #464).
root struct Src { a: u8[>..] }
root struct Dst { b: u8[>..] }
recursive fn f(src: Src&, dst: Dst&, s: const u8[:], n: i64) -> const u8[:] {
    if n == 0 {
        dst.b.clear();
        print(s[0]);
        dst.b.push(1);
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
