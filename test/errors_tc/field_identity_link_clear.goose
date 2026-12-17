// error: cannot call clear_next, which may shrink b.text while s is still used
// clear_next clears the text of the S that a links to, which is b's, while s
// views b.text. Lying in an S's text says nothing of which S: that is any the
// argument leads to (§5.1, §9.2).
root struct S { next: S&?, text: u8[>..] }

fn clear_next(a: S&) {
    let n = a.next;
    if n { n.text.clear(); }
}

fn main() {
    var b = S { null, [2] };
    var a = S { b, [1] };
    let s = b.text[..];
    clear_next(a);
    print(s[0]);
}
