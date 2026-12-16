// f clears the text of the S that a links to while viewing spare, a variable
// that is neither a root struct nor a named result, so never a field's storage
// (§5.1, §9.2).
root struct S { next: S&?, text: u8[>..] }
fn clear_len(dst: u8[>..]&, s: const u8[:]) -> i64 {
    dst.clear();
    return s.len;
}
fn f(a: S&, dst: u8[>..]&) -> i64 {
    let b = a.next;
    if b { return clear_len(b.text, dst[..]); }
    return 0;
}
fn main() {
    var b = S { null, [2] };
    var a = S { b, [1] };
    var spare: u8[>..] = [3];
    print(f(a, spare));
}
