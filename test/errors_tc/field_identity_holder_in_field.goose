// error: cannot call clear_and_use: it shrinks d.text while b is still used
// b refers to s.box, a holder in a field of S whose slice views d.text: a
// reference to a holder counts as what the holder holds (§5.1, §9.2).
root struct D { text: u8[>..] }
struct SliceBox { s: const u8[:] }
root struct S { box: SliceBox }
fn clear_and_use(d: D&, b: SliceBox&) -> u8 {
    d.text.clear();
    return b.s[0];
}
fn main() {
    var d = D { [42] };
    var s = S { SliceBox { d.text[..] } };
    print(clear_and_use(d, s.box));
}
