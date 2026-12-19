// error: cannot call clear_next, which may shrink second.text while s is still used
// The link can lead to the very field s views (§5.1).
root struct Buffer { next: Buffer&?, text: u8[>..] }

fn clear_next(b: Buffer&) {
    let next = b.next;
    if next { next.text.clear(); }
}

fn main() {
    var second = Buffer { null, [2] };
    var first = Buffer { second, [] };
    let s = second.text[..];
    clear_next(first);
    print(s[0]);
}
