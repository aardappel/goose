// error: an optional index equals only null, or an index of the same array
// A number says nothing of the array (§3.11).
var nodes: i32[>..] = [];
type NodeId = u32 in nodes;
type MaybeNode = u32 in? nodes;
fn main() {
    nodes.push(1);
    var m: MaybeNode = 0 as NodeId;
    print(m == 0);
}
