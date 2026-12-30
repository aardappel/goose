// error: only a local is narrowed by a test: bind `h.first` to a local
// A test narrows a local, not a field, which other code may write (§3.8).
var nodes: i32[>..] = [];
type NodeId = u32 in nodes;
type MaybeNode = u32 in? nodes;
struct Heads { first: MaybeNode }
fn main() {
    nodes.push(1);
    let h = Heads { first: 0 as NodeId };
    if h.first { print(nodes[h.first]); }
}
