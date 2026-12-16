// error: cannot call clear_and_use: it shrinks d.text while slot is still used
// slot refers to sl, a variable that is not a root struct, but the slice sl
// holds views d.text: a reference to a slice slot counts as what the slot
// holds (§5.1, §9.2).
root struct D { text: u8[>..] }
fn clear_and_use(d: D&, slot: (const u8[:])&) -> u8 {
    d.text.clear();
    return slot[0];
}
fn main() {
    var d = D { [42] };
    let sl: const u8[:] = d.text[..];
    print(clear_and_use(d, sl));
}
