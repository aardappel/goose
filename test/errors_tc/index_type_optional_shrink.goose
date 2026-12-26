// error: an index type names nodes, so its length never goes down
// An optional index relies on the length as an index does (§3.11).
var nodes: i32[>..] = [];
type NodeId = u32 in nodes;
type MaybeNode = u32 in? nodes;
fn main() {
    nodes.push(1);
    var m: MaybeNode = 0 as NodeId;
    nodes.pop();
    print(m);
}
