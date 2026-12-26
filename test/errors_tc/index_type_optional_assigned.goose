// error: a u32 in? nodes must be known not to be null before use
// An assignment ends what a test showed (§3.8).
var nodes: i32[>..] = [];
type NodeId = u32 in nodes;
type MaybeNode = u32 in? nodes;
fn main() {
    nodes.push(1);
    var m: MaybeNode = 0 as NodeId;
    if m {
        m = null;
        print(nodes[m]);
    }
}
