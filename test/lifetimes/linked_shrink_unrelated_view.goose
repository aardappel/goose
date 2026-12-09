// xfail: typecheck cannot call clear_next, which shrinks g while s is still used
// clear_next clears the text of the buffer its argument links to. first's record leads only to second, so the call frees no global u8[>..] the caller views, as through a reference field in holder_arg_bound_targets (§5.1).
root struct Buffer { next: Buffer&?, text: u8[>..] }

var g: u8[>..] = [1];

fn clear_next(b: Buffer&) {
    let next = b.next;
    if next { next.text.clear(); }
}

fn main() {
    var second = Buffer { null, [2] };
    var first = Buffer { second, [] };
    let s = g[..];
    clear_next(first);
    print(s.len, " ", second.text.len);
}
