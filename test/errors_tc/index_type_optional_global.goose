// error: only a local is narrowed by a test: bind `head` to a local
// Any call may assign a global (§3.8).
var nodes: i32[>..] = [];
type NodeId = u32 in nodes;
type MaybeNode = u32 in? nodes;
var head: MaybeNode = null;
fn main() { if head { print(nodes[head]); } }
