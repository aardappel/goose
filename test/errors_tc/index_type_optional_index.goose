// error: a u32 in? nodes must be known not to be null before use
// It may be null until a test shows otherwise (§3.11).
var nodes: i32[>..] = [];
type NodeId = u32 in nodes;
type MaybeNode = u32 in? nodes;
fn main() {
    nodes.push(1);
    var m: MaybeNode = 0 as NodeId;
    print(nodes[m]);
}
