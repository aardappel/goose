// next_text returns the text of an S that a leads to; spare is a variable of
// its own, which no root struct's field is (§5.1).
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
    let s = next_text(a);
    spare.clear();
    print(s.len);
}
