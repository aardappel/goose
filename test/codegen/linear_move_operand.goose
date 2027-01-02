// An argument is read before a later one runs (§2), which here moves the
// linear value it tests out of the same variable.
struct Node { v: i64 }
struct Task { buf: linear Node? = null, n: i64 = 0 }
var nodes: Node[>..] = [];
trusted fn make() -> linear Node& { return nodes.push(Node { 9 }); }
trusted fn dispose(v: linear Node?) { if v { print("disposed ", v.v); } }
recursive fn observe(had: bool, t: Task, depth: i64) -> bool {
    if depth > 0 { return observe(had, t, depth - 1); }
    var u: Task = t;
    dispose(take(u.buf));
    return had;
}
fn main() {
    var t = Task { buf: make(), n: 1 };
    print(observe(t.buf != null, t, 1));
}
