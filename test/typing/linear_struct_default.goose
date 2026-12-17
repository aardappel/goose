struct Node { v: i64 }
var nodes: Node[>..] = [];
trusted fn make() -> linear Node& { return nodes.push(Node { 2 }); }
trusted fn drop(v: linear Node?) {
    if v { print(v.v); }
}
struct Owned { field: linear Node? = make() }
fn dispose(v: Owned) { drop(take(v.field)); }

fn main() {
    let v = default<Owned>();
    drop(take(v.field));
    dispose(default<Owned>());
}
