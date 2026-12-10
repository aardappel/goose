// error: cannot call f: it shrinks b.text while xs is still used
// The back edge passes b for a, and the by-value Box keeps a's class out of the
// pool rule, so xs views b.text across its shrink (§5.1, §7.8).
// s, which f never reads, is a.text's view at the entry call and o.text's at
// the back edge: the entry call roots it at a's text field, which the back edge
// would misname as an Other's (step keeps o inexact in main).
root struct Target { text: u8[>..] }
root struct Other { next: Other&?, text: u8[1] }
struct Box { t: Target& }

fn step(o: Other&) -> Other& {
    let n = o.next;
    if n { return n; }
    return o;
}

recursive fn f(a: Target&, ha: Box, b: Target&, o: Other&, s: const u8[:], n: i64) -> u8 {
    if n > 0 {
        return f(b, Box { b }, b, o, o.text[..], n - 1);
    } else {
        let xs = a.text[..];
        b.text.clear();
        return xs[0];
    }
}

fn main() {
    var t1 = Target { text: [1] };
    var t2 = Target { text: [2] };
    var o = Other { null, [3] };
    print(f(t1, Box { t1 }, t2, step(o), t1.text[..], 1));
}
