// As growth_through_two_parameters, with p out of a struct, variable-size
// elements, and a callee that is not inlined (§9.1).
struct Holder { r: u8[][>..]&, n: i64 }
recursive fn third(p: u8[][>..]&, q: u8[][>..]&, n: i64) {
    if n > 1 { third(p, q, n - 1); }
    p.push("aaaaaaaaaaaa");
    q.push("b");
    p.push("cc");
    q.push("dddddddddddddddddddd");
}
fn second(h: Holder, q: u8[][>..]&) { third(h.r, q, h.n); }
fn main() {
    var a: u8[][>..] = ["start"];
    fn nested(x: u8[][>..]&) { second(Holder { x, 2 }, a); }
    nested(a);
    print(a);
}
