// error: cannot call drop, which changes the length of s
// As push_limited_link_shrinks, with the shrink in a function that the
// pushed element's block calls (§4.2).
struct N { v: i64 }
struct L { n: N&<u32> }
struct S { n: N, l: L[..4] }
fn drop(l: L[..4]&) { l.pop(); }
fn main() {
    var s = S { N { 5 }, [] };
    s.l.push(L { s.n });
    s.l.push({ drop(s.l); L { s.n } });
    print(s.l.len);
}
