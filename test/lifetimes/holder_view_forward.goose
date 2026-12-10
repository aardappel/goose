// mid forwards hb's view of s1.a, while inner clears s2.b viewing the a of the
// Source that src links to: another field (§5.1).
root struct Source { next: Source&?, a: u8[>..], b: u8[>..] }
struct SliceBox { s: const u8[:] }

fn clear_len(dst: u8[>..]&, xs: const u8[:]) -> i64 {
    dst.clear();
    return xs.len;
}

fn inner(src: Source&, dst: u8[>..]&, s: const u8[:]) -> i64 {
    let n = src.next;
    if n {
        return clear_len(dst, n.a[..]);
    } else {
        return s.len;
    }
}

fn mid(src: Source&, dst: u8[>..]&, hb: SliceBox) -> i64 {
    return inner(src, dst, hb.s);
}

fn main() {
    var s2 = Source { null, [3], [4] };
    var s1 = Source { s2, [1], [2] };
    print(mid(s1, s2.b, SliceBox { s1.a[..] }));
}
