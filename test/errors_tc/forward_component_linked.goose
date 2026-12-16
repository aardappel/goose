// error: cannot call mid: it shrinks b.text while
// error: may refer into b.text
// mid forwards a view of a.text that its specialization roots at src's text
// field, and inner views the text of the Source that src links to, which is b,
// while clearing b.text (§5.1).
root struct Source { next: Source&?, text: u8[>..] }

fn clear_len(dst: u8[>..]&, xs: const u8[:]) -> i64 {
    dst.clear();
    return xs.len;
}

fn inner(src: Source&, dst: u8[>..]&, s: const u8[:]) -> i64 {
    let n = src.next;
    if n { return clear_len(dst, n.text[..]); }
    return s.len;
}

fn mid(src: Source&, dst: u8[>..]&, s: const u8[:]) -> i64 {
    return inner(src, dst, s);
}

fn main() {
    var b = Source { null, [2] };
    var a = Source { b, [1] };
    print(mid(a, b.text, a.text[..]));
}
