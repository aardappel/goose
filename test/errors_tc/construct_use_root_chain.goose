// error: cannot assign dst.text while head.next is still used: a reference to what may hold a reference or slice into it
// head leads to dst through middle. The last link leads back to head.
root struct S { next: S&?, text: u8[>..] }
fn step(s: S&) -> S& {
    let n = s.next;
    if n { return n; }
    return s;
}
fn main() {
    var dst = S { null, [9, 8] };
    var middle = S { dst, [5] };
    var head = S { middle, [6] };
    dst.next .= head;
    dst.text = [step(step(head)).text[1], step(step(head)).text[0]];
    print(dst.text[0], " ", dst.text[1]);
}
