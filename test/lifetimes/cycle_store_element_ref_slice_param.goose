// f stores a reference to an element of a.text into b while also taking a
// slice of a.text, which it never stores. Master rooted s at a.text, and a
// slice there kept the field out of the storage a cycle may store references
// into; a recursive fn no longer roots one parameter at another's field
// (§7.8).
root struct Source { text: u8[>..] }
struct Box { r: u8&? }

recursive fn f(a: Source&, b: Box&, s: const u8[:], n: i64) -> i64 {
    if n > 0 {
        let r .= a.text[0];
        b.r .= r;
        return f(a, b, s, n - 1);
    }
    return s.len;
}

fn main() {
    var src = Source { text: [7] };
    var box = Box { r: null };
    print(f(src, box, src.text[..], 1));
    let x = box.r;
    if x { print(x); }
}
