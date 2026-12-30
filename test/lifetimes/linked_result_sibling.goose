// The linked owner may be any Buffer, but text is never its other field.
root struct Buffer { next: Buffer&?, text: u8[>..], other: u8[>..] }

fn next_text(b: Buffer&) -> const u8[:] {
    let next = b.next;
    if next { return next.text[..]; }
    return "";
}

fn relay(b: Buffer&) -> const u8[:] { return next_text(b); }

fn main() {
    var second = Buffer { null, [1], [2] };
    var first = Buffer { second, [], [] };
    let s = relay(first);
    second.other.clear();
    print(s.len, " ", second.other.len);
}
