// xfail: accepts-invalid
// error: cannot clear second.text while s is still used
// next_text returns a slice of the buffer its argument links to, so s views second.text across the clear (§5.1).
root struct Buffer { next: Buffer&?, text: u8[>..] }

fn next_text(b: Buffer&) -> const u8[:] {
    let next = b.next;
    if next { return next.text[..]; }
    return "";
}

fn main() {
    var second = Buffer { null, [1] };
    var first = Buffer { second, [] };
    let s = next_text(first);
    second.text.clear();
    print(s.len);
}
