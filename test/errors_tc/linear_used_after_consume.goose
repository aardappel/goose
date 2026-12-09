// error: h was consumed at
// A consumed variable holds nothing: not even a borrow may read it.
struct Node { v: i64 }
var nodes: Node[>..] = [];
trusted fn make(v: i64) -> linear Node& { return nodes.push(Node { v: v }); }
trusted fn drop_node(h: linear Node&) {}
fn show(n: Node&) { print(n.v); }
fn main() { let h = make(1); drop_node(h); show(h); }
