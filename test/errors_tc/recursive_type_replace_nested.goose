// error: a value of type Node[] is frozen at construction (§4.4); rebuild its container instead
struct Node { v: i32, kids: Node[] }
fn main() {
    var out: Node[>..] = [];
    let n = out.push(Node { v: 1, kids: [] });
    n.kids = [Node { v: 2, kids: [] }];
}
