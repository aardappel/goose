// A view of some linked root struct's field, which no call can tell whose, is
// still of that field: not of another field, of another root type's, nor of a
// variable that is no root struct (§3.4, §5.1).
root struct S { next: S&?, a: u8[>..], b: u8[>..] }
root struct D { text: u8[>..] }
struct SliceBox { s: const u8[:] }

fn clear_get(dst: u8[>..]&, xs: const u8[:]) -> u8 {
    dst.clear();
    return xs[0];
}

fn linked(s: S&, dst: u8[>..]&) -> u8 {
    let n = s.next;
    if n { return clear_get(dst, n.a[..]); }
    return 0;
}

// hb's view of s.a is of the same field as the linked one.
fn both(s: S&, dst: u8[>..]&, hb: SliceBox) -> u8 {
    return linked(s, dst) + hb.s[0];
}

fn main() {
    var s2 = S { null, [3], [4] };
    var s1 = S { s2, [10], [2] };
    var d = D { [5] };
    var spare: u8[>..] = [6];
    print(linked(s1, s2.b), " ", linked(s1, d.text), " ", linked(s1, spare));
    s2.b.push(4);
    print(both(s1, s2.b, SliceBox { s1.a[..] }), " ", s2.b.len, " ", d.text.len, " ", spare.len);
}
