// error: cannot end a block with a value that may point into d.text
// The block's value holds a view of d.text stored into s2.box after the defer,
// which clears d.text once the value is complete; where the holder lies says
// nothing of where it points (§5.1, §6.6).
root struct S { next: S&?, box: SliceBox }
struct SliceBox { s: const u8[:] }
struct Outer { b: SliceBox& }
root struct D { text: u8[>..] }

fn get_next(x: S&) -> S& {
    let n = x.next;
    if n { return n; }
    return x;
}

fn main() {
    var d = D { [1, 2, 3] };
    var s2 = S { null, SliceBox { "" } };
    var s1 = S { s2, SliceBox { "" } };
    let o = {
        defer { d.text.clear(); }
        s2.box.s = d.text[..];
        let n = get_next(s1);
        Outer { b: n.box }
    };
    print(o.b.s[0]);
}
