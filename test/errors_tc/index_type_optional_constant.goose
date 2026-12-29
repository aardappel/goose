// error: only `x as u32 in? nodes` makes one
// A number becomes one through the check (§3.11).
var nodes: i32[>..] = [];
type NodeId = u32 in nodes;
type MaybeNode = u32 in? nodes;
fn main() {
    nodes.push(1);
    var m: MaybeNode = 0 as NodeId;
    m = 0;
    print(m);
}
