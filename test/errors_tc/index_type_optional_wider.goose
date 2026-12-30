// error: expected a value of type u64 in? nodes, got u32 in? nodes
// The nulls of two widths differ (§3.11).
var nodes: i32[>..] = [];
type NodeId = u32 in nodes;
type MaybeNode = u32 in? nodes;
fn main() {
    nodes.push(1);
    var m: MaybeNode = 0 as NodeId;
    let w: u64 in? nodes = m;
    print(w);
}
