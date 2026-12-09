// error: this linear Node& is dropped
// A call's linear result must be bound, passed on, stored or returned.
struct Node { v: i64 }
var nodes: Node[>..] = [];
trusted fn make(v: i64) -> linear Node& { return nodes.push(Node { v: v }); }
trusted fn drop_node(h: linear Node&) {}
fn show(n: Node&) { print(n.v); }
fn main() { make(1); }
