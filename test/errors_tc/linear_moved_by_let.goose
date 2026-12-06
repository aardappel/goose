// error: a was consumed at
// A declaration whose type holds a linear value takes one over.
struct Node { v: i64 }
var nodes: Node[>..] = [];
trusted fn make(v: i64) -> linear Node& { return nodes.push(Node { v: v }); }
trusted fn drop_node(h: linear Node&) {}
fn show(n: Node&) { print(n.v); }
fn main() { let a = make(1); let b: linear Node& = a; show(a); drop_node(b); }
