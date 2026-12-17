// error: cannot call clear_and_use: it shrinks d.text while slot is still used, and slot may refer into d.text
// slot refers to the slice field of the root struct s, which views d.text:
// what the field holds is what was stored there, as for a plain struct's
// field (§5.1).
root struct D { text: u8[>..] }
root struct S { box: const u8[:] }
fn clear_and_use(d: D&, slot: (const u8[:])&) -> u8 {
    d.text.clear();
    d.text.push(99);
    return slot[0];
}
fn main() {
    var d = D { [42] };
    var s = S { d.text[..] };
    print(clear_and_use(d, s.box));
}
