// As result_linked_other_array, with grow-shrink arrays (§5.2).
root struct S { next: S&?, text: u8[>..<] }

fn next_text(a: S&) -> const u8[:] {
    let b = a.next;
    if b { return b.text[..]; }
    return a.text[..];
}

fn main() {
    var b = S { null, [2] };
    var a = S { b, [1] };
    var spare: u8[>..<] = [3];
    let s = next_text(a);
    spare.clear();
    print(s.len);
}
