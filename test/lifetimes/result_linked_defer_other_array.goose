// As result_linked_other_array, with the clear in a defer at the end of the
// block that makes the view (§5.1, §6.6).
root struct S { next: S&?, text: u8[>..] }

fn next_text(a: S&) -> const u8[:] {
    let b = a.next;
    if b { return b.text[..]; }
    return a.text[..];
}

fn main() {
    var b = S { null, [2] };
    var a = S { b, [1] };
    var spare: u8[>..] = [3];
    let s = {
        defer { spare.clear(); }
        next_text(a)
    };
    print(s.len);
}
