// xfail: stdout-O0 [0, 2]
// p, which comes out of an array of references, and q refer to the same array,
// as references may (§9.1), so each push lands behind the one before it.
fn third(p: i64[>..]&, q: i64[>..]&) {
    p.push(1);
    q.push(2);
    p.push(3);
}
fn second(h: i64[>..]&[1], q: i64[>..]&) { third(h[0], q); }
fn main() {
    var a: i64[>..] = [0];
    fn nested(x: i64[>..]&) {
        let h: i64[>..]&[1] = [x];
        second(h, a);
    }
    nested(a);
    print(a);
}
