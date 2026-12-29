// error: a u32 in? nodes must be known not to be null before use
// A bound has no null either (§3.11).
var nodes: i32[>..] = [];
type NodeId = u32 in nodes;
type MaybeNode = u32 in? nodes;
fn main() {
    nodes.push(1);
    var m: MaybeNode = 0 as NodeId;
    let b: u32 upto nodes = m;
    print(b);
}
