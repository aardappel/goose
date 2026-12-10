// As holder_view_forward, forwarding a view held through a reference to a slice
// (§5.1).
root struct Source { next: Source&?, a: u8[>..], b: u8[>..] }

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

fn mid(src: Source&, dst: u8[>..]&, sr: const u8[:]&, t: const u8[:]) -> i64 {
    let _ = t.len;
    return inner(src, dst, sr);
}

fn main() {
    var s2 = Source { null, [3], [4] };
    var s1 = Source { s2, [1], [2] };
    var sl: const u8[:] = s1.a[..];
    print(mid(s1, s2.b, sl, s1.a[..]));
}
