// error: the writable reference bound to it at
// Nor does a test made before the reference was (§3.11).
var nodes: i32[>..] = [];
type NodeId = u32 in nodes;
type MaybeNode = u32 in? nodes;
fn main() {
    nodes.push(1);
    var m: MaybeNode = 0 as NodeId;
    if m {
        let r = &m;
        r = null;
        print(nodes[m]);
    }
}
