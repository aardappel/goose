// error: storing a reference rooted at a.text, which does not outlive the destination
// As cycle_store_element_ref_slice_param, with src in a block that ends before
// box is read: what f stores into box must outlive it (§9.2).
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
    var box = Box { r: null };
    if true {
        var src = Source { text: [7] };
        print(f(src, box, src.text[..], 1));
    }
    let x = box.r;
    if x { print(x); }
}
