// The returned slice views some Buffer's text. Clearing a standalone
// array, another type's text or a sibling field cannot free it (§5.1).
root struct Buffer { next: Buffer&?, text: u8[>..], spare: u8[>..] }
root struct Other { text: u8[>..] }
struct View { s: const u8[:] }

fn next_text(b: Buffer&) -> const u8[:] {
    let next = b.next;
    if next { return next.text[..]; }
    return "";
}

fn main() {
    var second = Buffer { null, [7], [2] };
    var first = Buffer { second, [], [] };
    var spare: u8[>..] = [3];
    var other = Other { [4] };
    let s = next_text(first);
    let view = View { s };
    spare.clear();
    other.text.clear();
    second.spare.clear();
    print(s[0], " ", view.s[0], " ", spare.len, " ", other.text.len, " ", second.spare.len);
}
