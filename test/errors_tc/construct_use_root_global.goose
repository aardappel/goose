// error: cannot use head in the value assigned to dst.text: head may lead to dst.text
// A global's link, too, can lead to the field being rebuilt (§4.4).
root struct S { next: S&?, text: u8[>..] }
var dst = S { null, [9, 8] };
var head = S { dst, [5] };
fn step(s: S&) -> S& {
    let n = s.next;
    if n { return n; }
    return s;
}
fn main() {
    dst.text = [step(head).text[1], step(head).text[0]];
    print(dst.text[0], " ", dst.text[1]);
}
