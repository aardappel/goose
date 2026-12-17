// A reference to a root struct's slice field, passed on or returned, leads
// to what was stored in the field: a clear of an array it does not view is
// no shrink of it (§5.1).
root struct D { text: u8[>..] }
root struct S { box: const u8[:] }

fn clear_and_use(d: D&, slot: (const u8[:])&) -> u8 {
    d.text.clear();
    d.text.push(99);
    return slot[0];
}

fn peek(w: S&) -> (const u8[:])& { return w.box; }

fn clear_get(d: D&, s: const u8[:]) -> u8 {
    d.text.clear();
    d.text.push(99);
    return s[0];
}

fn main() {
    var d = D { [42] };
    var e = D { [7] };
    var s = S { e.text[..] };
    print(clear_and_use(d, s.box), " ", clear_get(d, peek(s)));
    let other: u8[] = [1, 2];
    var t = S { other[..] };
    print(clear_and_use(d, t.box), " ", clear_get(d, peek(t)), " ", d.text[0]);
}
