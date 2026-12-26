// error: the writable reference bound to it at
// A write through the reference is not followed, so a test shows nothing (§3.11).
var nodes: i32[>..] = [];
type NodeId = u32 in nodes;
type MaybeNode = u32 in? nodes;
fn main() {
    nodes.push(1);
    var m: MaybeNode = 0 as NodeId;
    let r = &m;
    if m {
        r = null;
        print(nodes[m]);
    }
}
