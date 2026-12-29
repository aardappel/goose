// error: bind the reference to a copy of it, or test a copy
// The use relies on nothing else writing the variable (§3.11).
var nodes: i32[>..] = [];
type NodeId = u32 in nodes;
type MaybeNode = u32 in? nodes;
fn main() {
    nodes.push(1);
    var m: MaybeNode = 0 as NodeId;
    for i in 2 {
        if m { print(nodes[m]); }
        let r = &m;
        r = null;
    }
}
