// error: copy of a linear Window, which holds a linear value
// A struct that is itself the claim is borrowed through a reference, never copied.
struct Node { v: i64 }
var nodes: Node[>..] = [];
trusted fn make(v: i64) -> linear Node& { return nodes.push(Node { v: v }); }
trusted fn drop_node(h: linear Node&) {}
fn show(n: Node&) { print(n.v); }
struct Window { id: u64 }
trusted fn open() -> linear Window { return Window { id: 1 }; }
trusted fn close(w: linear Window) {}
fn main() { let w = open(); let c = copy(w); close(w); }
