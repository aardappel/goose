// error: cannot clear b.text while s is still used: it may hold a reference or slice into it
// pick returns its own view or a view of the text of the S that a links to,
// which is b, so s may view b.text, which the clear frees. Both views lie in
// an S's text, so field identity does not tell them apart (§5.1, §9.2).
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
