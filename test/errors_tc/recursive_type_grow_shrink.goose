// error: grow-shrink array elements must be fixed-size: Node
// An element that holds elements of its own type inline is never fixed-size
// (§3.4), so a stack of them has nothing to pop by.
struct Node { v: i32, kids: Node[] }
recursive fn f(d: i32) -> Node[>..<] {
    var out: Node[>..<] = [];
    if d > 0 { out.push(Node { v: d, kids: f(d - 1) }); }
    return out;
}
fn main() { print(f(2)); }
