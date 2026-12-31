// error: cannot call g, which grows out: the element pushed into out is still under construction, and the growth would land inside it (§1.3)
struct Node { v: i32, kids: Node[] }
fn f(d: i32) -> Node[>..] {
    var out: Node[>..] = [];
    recursive fn g(d: i32) -> Node[>..] {
        var inner: Node[>..] = [];
        if d > 0 {
            inner.push(Node { v: d, kids: g(d - 1) });
            out.push(Node { v: 7, kids: [] });
        }
        return inner;
    }
    out.push(Node { v: d, kids: g(d) });
    return out;
}
fn main() { print(f(3)); }
