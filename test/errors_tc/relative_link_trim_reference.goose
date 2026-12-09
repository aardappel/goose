// error: zero bytes are no value of type Node, which a link points at
// A zeroed Node's p would be a null i64&, and a link may still name a removed Node in a discarded page (§§1.2, 5.1).
import os;

let G = 5;
struct Node { p: const i64&, next: Node&<u32>? }

fn main() {
    var nodes: Node[>..] = [Node { p: G }, Node { p: G }];
    nodes[0].next .= nodes[1];
    nodes.pop();
    assert(trim_memory());
}
