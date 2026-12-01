// error: cannot release s while r is still used
// The same order with a reference handle: the release before the use of the
// view at the exit is refused whichever kind the handle is.
struct Node { v: i64 }
var nodes: Node[>..] = [];
trusted fn make(v: i64) -> own Node& { return nodes.push(Node { v: v }); }
trusted fn drop_node(h: own Node&) {}
fn show(n: Node&) { print(n.v); }
fn main() {
    let s = make(1);
    let r: Node& = s;
    defer show(r);       // written first: its body runs after the release
    defer drop_node(s);  // releases the handle before the use
}
