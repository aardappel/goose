// error: cannot call clear_and_use: it shrinks r.text while s is still used
// r.view is a slice stored in a field of R, so r.view[..] reaches what it
// views, r.text, not the field view itself (§5.1, §9.2).
root struct R { text: u8[>..], view: const u8[:] }
fn clear_and_use(r: R&, s: const u8[:]) -> u8 {
    r.text.clear();
    return s[0];
}
fn main() {
    var r = R { [42], "" };
    r.view = r.text[..];
    print(clear_and_use(r, r.view[..]));
}
