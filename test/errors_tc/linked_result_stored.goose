// error: cannot clear second.text while view is still used
// The returned slice still views second.text after a store (§5.1).
struct View { s: const u8[:] }
root struct Buffer { next: Buffer&?, text: u8[>..] }

fn next_text(b: Buffer&) -> const u8[:] {
    let next = b.next;
    if next { return next.text[..]; }
    return "";
}

fn main() {
    var second = Buffer { null, [1] };
    var first = Buffer { second, [] };
    let view = View { next_text(first) };
    second.text.clear();
    print(view.s.len);
}
