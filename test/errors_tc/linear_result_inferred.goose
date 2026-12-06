// error: the result type of pass is inferred, which does not say that the linear value h holds moves out
// error: declare it (-> linear Node&)
// An inferred result takes over a linear value nothing holds yet, and none a
// variable holds.
struct Node { v: i64 }
var nodes: Node[>..] = [];
trusted fn make(v: i64) -> linear Node& { return nodes.push(Node { v: v }); }
trusted fn drop_node(h: linear Node&) {}
fn pass(h: linear Node&) { h }
fn main() { drop_node(pass(make(1))); }
