// error: cannot use r.text in the value assigned to out.text: r may lead to out.text
// Distinct arguments tell the owners apart, but not the one a call
// reached through a link (§4.4, §9.2).
root struct S { next: S&?, text: u8[>..] }
fn step(s: S&) -> S& {
    let n = s.next;
    if n { return n; }
    return s;
}
fn fill(out: S&, h: S&) {
    let r .= step(h);
    out.text = [r.text[1], r.text[0]];
}
fn main() {
    var dst = S { null, [9, 8] };
    var head = S { dst, [5] };
    fill(dst, head);
    print(dst.text[0], " ", dst.text[1]);
}
