// error: cannot use h in the value assigned to out.text: h may lead to out.text
// The two parameters name different owners, but the second holds a link
// to the first. The same specialization serves both calls (§4.4).
root struct S { next: S&?, text: u8[>..<] }
fn swapped(h: S&) -> u8[>..<] {
    let n = h.next;
    if n { return [n.text[1], n.text[0]]; }
    return [0, 0];
}
fn fill<T>(out: T&, h: T&) { out.text = swapped(h); }
fn main() {
    var dst = S { null, [9, 8] };
    var head = S { dst, [5] };
    var spare = S { null, [] };
    fill(spare, head);
    fill(dst, head);
    print(dst.text[0], " ", dst.text[1]);
}
