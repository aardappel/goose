// error: .push is not available on Node[]
// The array inside an element is closed once the element is built (§4.4):
// what lies behind it could be anything by then.
struct Node { v: i32, kids: Node[] }
fn main() {
    var out: Node[>..] = [];
    let n = out.push(Node { v: 1, kids: [] });
    n.kids.push(Node { v: 2, kids: [] });
}
