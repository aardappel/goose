// error: expected a value of type u32 in? other, got u32 in? nodes
// An index of one array is none of another (§3.11).
var nodes: i32[>..] = [];
type NodeId = u32 in nodes;
type MaybeNode = u32 in? nodes;
var other: i32[>..] = [];
fn main() {
    nodes.push(1);
    var m: MaybeNode = 0 as NodeId;
    let o: u32 in? other = m;
    print(o);
}
