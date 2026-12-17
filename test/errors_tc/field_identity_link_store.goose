// error: cannot clear text while b.box is still used
// set stores a view of text into the box of the S that a links to, which is
// b's, so clearing text frees what b.box.sl views. Lying in an S's box says
// nothing of which S (§5.1, §9.2).
struct Box { sl: const u8[:] }
root struct S { next: S&?, box: Box }

fn put(b: Box&, xs: const u8[:]) { b.sl = xs; }

fn set(a: S&, xs: const u8[:]) {
    let bs = a.next;
    if bs { put(bs.box, xs); }
}

fn main() {
    var text: u8[>..] = [42];
    var b = S { null, Box { "" } };
    var a = S { b, Box { "" } };
    set(a, text[..]);
    text.clear();
    print(b.box.sl[0]);
}
