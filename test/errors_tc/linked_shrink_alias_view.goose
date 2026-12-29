// error: cannot call relay, which may shrink second.text while s is still used
root struct Buffer { next: Buffer&?, text: u8[>..] }

fn clear_next(b: Buffer&) {
    let next = b.next;
    if next { next.text.clear(); }
}

fn relay(b: Buffer&) { clear_next(b); }

fn main() {
    var second = Buffer { null, [2] };
    var first = Buffer { second, [] };
    let s = second.text[..];
    relay(first);
    print(s.len);
}
