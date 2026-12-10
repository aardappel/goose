// error: cannot clear b.text while s is still used: it may hold a reference or slice into it
// pick returns its own view or one of the text of the S that a links to. At the
// call, the result lies within an S's text that a only bounds, not in a.text,
// so the clear of b.text frees what s may view (§5.1).
root struct S { next: S&?, text: u8[>..] }
fn pick(own: const u8[:], a: S&) -> const u8[:] {
    let b = a.next;
    if b { return b.text[..]; }
    return own;
}
fn main() {
    var b = S { null, [2] };
    var a = S { b, [1] };
    let s = pick(a.text[..], a);
    b.text.clear();
    print(s.len);
}
