// error: cannot clear d.text while s is still used: it may hold a reference or slice into it
// As shrink_slice_ref_root_field, with the slice loaded through a reference
// to the field that a call returned (§5.1).
root struct Dst { text: u8[>..] }
root struct Link { box: const u8[:] }
fn peek(w: Link&) -> (const u8[:])& { return w.box; }
fn clear_get(d: Dst&, s: const u8[:]) -> u8 {
    d.text.clear();
    d.text.push(99);
    return s[0];
}
fn main() {
    var d = Dst { [2] };
    var a = Link { d.text[..] };
    print(clear_get(d, peek(a)));
}
