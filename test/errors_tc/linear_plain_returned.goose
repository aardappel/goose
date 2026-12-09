// error: expected a linear value of type linear Node&, got a Node&
struct Node { v: i64 }
var nodes: Node[>..] = [];
trusted fn make(v: i64) -> linear Node& { return nodes.push(Node { v: v }); }
trusted fn drop_node(h: linear Node&) {}
fn show(n: Node&) { print(n.v); }
fn fake() -> linear Node& { return nodes.push(Node { v: 1 }); }
fn main() { drop_node(fake()); }
