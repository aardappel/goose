// error: cannot call f, which shrinks b.text while xs is still used
// As cycle_box_component_shrink, with the shrink in the recursive call.
// s, which f never reads, is a.text's view at the entry call and o.text's at
// the back edge: the entry call roots it at a's text field, which the back edge
// would misname as an Other's (step keeps o inexact in main).
root struct Target { text: u8[>..] }
root struct Other { next: Other&?, text: u8[>..] }
struct Box { t: Target& }

fn step(o: Other&) -> Other& {
    let n = o.next;
    if n { return n; }
    return o;
}

recursive fn f(a: Target&, ha: Box, b: Target&, o: Other&, s: const u8[:], n: i64) -> u8 {
    if n > 0 {
        let xs = b.text[..];
        let _ = f(b, Box { b }, b, o, o.text[..], n - 1);
        return xs[0];
    } else {
        a.text.clear();
        return 0;
    }
}

fn main() {
    var t1 = Target { text: [1] };
    var t2 = Target { text: [2] };
    var o = Other { null, [3] };
    print(f(t1, Box { t1 }, t2, step(o), t1.text[..], 1));
}
