// error: cannot assign dst.text (which slot may point at) while h.next is still used
// linked_text returns some S's text, not necessarily first's (§4.4, §9.2).
root struct S { next: S&?, text: u8[>..] }
fn linked_text(s: S&) -> u8[>..]& {
    let n = s.next;
    if n { return n.text; }
    return s.text;
}
fn swap(s: S&) -> u8[>..] {
    let a .= linked_text(s);
    return [a[1], a[0]];
}
fn main() {
    var dst = S { null, [9, 8] };
    var first = S { dst, [4] };
    var h = S { dst, [5] };
    let slot .= linked_text(first);
    slot = swap(h);
    print(dst.text[0], " ", dst.text[1]);
}
