struct Node { v: i64 }
var nodes: Node[>..] = [];
trusted fn make() -> linear Node& { return nodes.push(Node { 9 }); }
trusted fn dispose(v: linear Node&) -> bool { print(v.v); true }

fn try_and(h: linear Node?) -> bool { h && dispose(h) }
fn try_or(h: linear Node?) -> bool { !h || dispose(h) }
fn main() {
    let a = try_and(make());
    let b = try_or(make());
    print(a, " ", b);
}
